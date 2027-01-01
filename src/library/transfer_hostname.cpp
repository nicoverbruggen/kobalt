#include "transfer_hostname.h"
#include "../../dependencies/mdns/mdns.h"
#include <QDateTime>
#include <cerrno>
#include <utility>

namespace kobalt::library::transfer {
namespace mdns {
namespace {
constexpr char hostname[] = "kobalt.local.";
constexpr char encoded[] = "\006kobalt\005local";
constexpr quint32 lifetime = 120;

mdns_record_t record(quint32 address, quint32 ttl)
{
    mdns_record_t result{};
    result.name = { MDNS_STRING_CONST(hostname) };
    result.type = MDNS_RECORDTYPE_A;
    result.rclass = MDNS_CLASS_IN;
    result.ttl = ttl;
    result.data.a.addr.sin_family = AF_INET;
    result.data.a.addr.sin_addr.s_addr = htonl(address);
    return result;
}

QByteArray packet(quint32 address, bool probing, quint32 ttl)
{
    char bytes[128]{};
    mdns_string_table_t names{};
    auto entry = record(address, ttl);
    void *next = bytes + sizeof(mdns_header_t);
    if (probing) {
        mdns_htons(bytes + 4, 1);
        mdns_htons(bytes + 8, 1);
        // Request multicast replies so a coexisting system responder cannot
        // consume a unicast conflict reply on the shared port.
        next = mdns_string_make(bytes, sizeof(bytes), next, MDNS_STRING_CONST(hostname), &names);
        if (!next)
            return {};
        next = mdns_htons(next, MDNS_RECORDTYPE_ANY);
        next = mdns_htons(next, MDNS_CLASS_IN);
    } else {
        mdns_htons(bytes + 2, 0x8400); // Authoritative response
        mdns_htons(bytes + 6, 1);
        entry.rclass |= MDNS_CACHE_FLUSH;
    }
    next = mdns_answer_add_record(bytes, sizeof(bytes), next, entry, &names);
    return next ? QByteArray(bytes, int(MDNS_POINTER_DIFF(next, bytes))) : QByteArray();
}
} // namespace

QByteArray probe(quint32 address)
{
    return packet(address, true, lifetime);
}

QByteArray announcement(quint32 address, bool goodbye)
{
    return packet(address, false, goodbye ? 0 : lifetime);
}

QByteArray legacyAnswer(const QByteArray &question, quint32 address)
{
    // Echo the ID and all questions, including compressed A/AAAA pairs.
    // The question section keeps its offsets. Omit any additional records.
    const auto *bytes = question.constData();
    const auto size = size_t(question.size());
    size_t end = sizeof(mdns_header_t);
    if (size < end)
        return {};
    const auto questions = mdns_ntohs(bytes + 4);
    if (!questions)
        return {};
    for (int i = 0; i < questions; ++i) {
        if (!mdns_string_skip(bytes, size, &end) || end + 4 > size)
            return {};
        end += 4;
    }
    constexpr size_t limit = 512;
    if (end + sizeof(encoded) + 10 + 4 > limit)
        return {};
    QByteArray result(bytes, int(end));
    result.resize(int(limit));
    auto *output = result.data();
    mdns_htons(output + 2, 0x8400);
    mdns_htons(output + 6, 1);
    mdns_htonl(output + 8, 0);
    mdns_string_table_t names{};
    const auto *last = mdns_answer_add_record(output, size_t(result.size()), output + end,
                                              record(address, 10), &names);
    if (!last)
        return {};
    result.resize(int(MDNS_POINTER_DIFF(last, output)));
    return result;
}

Action inspect(const QByteArray &packet, quint32 address, bool established)
{
    const auto *bytes = packet.constData();
    const auto size = size_t(packet.size());
    size_t offset = sizeof(mdns_header_t);
    if (size < offset || (mdns_ntohs(bytes + 2) & 0x780f))
        return Action::Ignore;
    const bool response = (mdns_ntohs(bytes + 2) & 0x8000) != 0;
    bool asked = false, multicast = false, known = false, conflict = false, defend = false;
    for (int section = 0; section != 4; ++section) {
        const auto count = mdns_ntohs(bytes + 4 + 2 * section);
        for (int i = 0; i < count; ++i) {
            size_t name = offset, expected = 0;
            if (!mdns_string_skip(bytes, size, &offset) || offset + (section ? 10 : 4) > size)
                return Action::Ignore;
            const bool ours =
                    mdns_string_equal(bytes, size, &name, encoded, sizeof(encoded), &expected);
            const auto type = mdns_ntohs(bytes + offset);
            const auto field = mdns_ntohs(bytes + offset + 2);
            const auto cls = field & 0x7fff;
            offset += 4;
            if (section == MDNS_ENTRYTYPE_QUESTION) {
                if (ours && (cls == MDNS_CLASS_IN || cls == MDNS_CLASS_ANY)
                    && (type == MDNS_RECORDTYPE_A || type == MDNS_RECORDTYPE_ANY)) {
                    asked = true;
                    if (!(field & MDNS_UNICAST_RESPONSE))
                        multicast = true;
                }
                continue;
            }
            const auto ttl = mdns_ntohl(bytes + offset);
            const auto length = mdns_ntohs(bytes + offset + 4);
            offset += 6;
            if (offset + length > size)
                return Action::Ignore;
            const auto start = offset;
            offset += length;
            if (!ours || cls != MDNS_CLASS_IN || !ttl)
                continue;
            const bool ipv4 = type == MDNS_RECORDTYPE_A && length == 4;
            const bool ipv6 = type == MDNS_RECORDTYPE_AAAA && length == 16;
            if (!ipv4 && !ipv6)
                continue;
            const auto peer = ipv4 ? mdns_ntohl(bytes + start) : 0;
            if (response) {
                // Yield even to a local responder that already owns this name.
                if (!established || ipv6 || peer != address)
                    conflict = true;
            } else if (section == MDNS_ENTRYTYPE_AUTHORITY && asked) {
                if (established)
                    defend = true;
                else if (ipv6 || peer > address)
                    conflict = true; // Later record wins simultaneous probes.
            } else if (section == MDNS_ENTRYTYPE_ANSWER && ipv4 && peer == address
                       && ttl >= lifetime / 2) {
                known = true;
            }
        }
    }
    if (conflict)
        return Action::Conflict;
    if (defend)
        return Action::Defend;
    if (!established || response || !asked || known)
        return Action::Ignore;
    return multicast ? Action::Answer : Action::Unicast;
}

int replyDelay(Action action, qint64 elapsed)
{
    // RFC 6762 section 6. A second host finishes its probes within 750 ms.
    const int interval = action == Action::Defend ? 250 : 1000;
    return elapsed >= interval ? 0 : interval - int(elapsed);
}
} // namespace mdns

#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
namespace {
// The hosts supply the address of the active wireless interface. Selecting
// it by IPv4 address also works when Qt omits PocketBook's interface.
bool join(int fd, quint32 address)
{
    const int yes = 1, ttl = 255;
#  ifdef IP_MULTICAST_ALL
    const int no = 0;
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_ALL, &no, sizeof(no));
#  endif
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(0xe00000fb); // 224.0.0.251
    local.sin_port = htons(MDNS_PORT);
    ip_mreq membership{};
    membership.imr_multiaddr = local.sin_addr;
    membership.imr_interface.s_addr = htonl(address);
    // Bind only the multicast group. Do not divert unicast replies from
    // another responder on the reader or try to displace an exclusive bind.
    return !setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes))
            && !bind(fd, reinterpret_cast<sockaddr *>(&local), sizeof(local))
            && !setsockopt(fd, IPPROTO_IP, IP_PKTINFO, &yes, sizeof(yes))
            && !setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl))
            && !setsockopt(fd, IPPROTO_IP, IP_TTL, &ttl, sizeof(ttl))
            && !setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, &membership.imr_interface,
                           sizeof(membership.imr_interface))
            && !setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &membership, sizeof(membership));
}

void reply(int fd, const QByteArray &answer, sockaddr_in &peer, const in_pktinfo &route)
{
    // Return only on the link that delivered the question, with the selected local source.
    iovec data{ const_cast<char *>(answer.constData()), size_t(answer.size()) };
    alignas(cmsghdr) char control[CMSG_SPACE(sizeof(in_pktinfo))]{};
    msghdr message{};
    message.msg_name = &peer;
    message.msg_namelen = sizeof(peer);
    message.msg_iov = &data;
    message.msg_iovlen = 1;
    message.msg_control = control;
    message.msg_controllen = sizeof(control);
    auto *header = CMSG_FIRSTHDR(&message);
    header->cmsg_level = IPPROTO_IP;
    header->cmsg_type = IP_PKTINFO;
    header->cmsg_len = CMSG_LEN(sizeof(in_pktinfo));
    in_pktinfo source{};
    source.ipi_ifindex = route.ipi_ifindex;
    source.ipi_spec_dst = route.ipi_spec_dst;
    memcpy(CMSG_DATA(header), &source, sizeof(source));
    sendmsg(fd, &message, MSG_DONTROUTE);
}
} // namespace

void Hostname::start(quint32 ip, std::function<void(bool)> callback)
{
    if (!ip || (ip >> 24) == 127 || socket >= 0)
        return;
    socket = ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (socket < 0 || !join(socket, ip))
        return stop();
    address = ip;
    changed = std::move(callback);
    notifier = std::make_unique<QSocketNotifier>(socket, QSocketNotifier::Read);
    QObject::connect(notifier.get(), &QSocketNotifier::activated, &timer, [this] { receive(); });
    timer.setSingleShot(true);
    timer.setTimerType(Qt::PreciseTimer);
    QObject::connect(&timer, &QTimer::timeout, &timer, [this] { advance(); });
    timer.start(int((QDateTime::currentMSecsSinceEpoch() + address) % 251));
}

bool Hostname::multicast(const QByteArray &packet)
{
    in_addr current{};
    socklen_t length = sizeof(current);
    if (packet.isEmpty() || getsockopt(socket, IPPROTO_IP, IP_MULTICAST_IF, &current, &length)
        || current.s_addr != htonl(address))
        return false;
    return !mdns_multicast_send(socket, packet.constData(), size_t(packet.size()));
}

void Hostname::advance()
{
    if (socket < 0)
        return;
    if (probes < 3) {
        if (!multicast(mdns::probe(address)))
            return stop();
        ++probes;
        timer.start(250);
        return;
    }
    // A transfer can keep the worker busy past the final probing interval.
    // Check already queued conflicts before making the address visible.
    if (!established) {
        receive();
        if (socket < 0)
            return;
    }
    if (!multicast(mdns::announcement(address)))
        return stop();
    lastAnswer.start();
    if (!established) {
        established = true;
        changed(true);
        timer.start(1000);
    }
}

void Hostname::receive()
{
    // Bound each turn so a busy LAN cannot monopolize the HTTP worker.
    for (int batch = 0; batch < 16 && socket >= 0; ++batch) {
        char bytes[9000];
        iovec data{ bytes, sizeof(bytes) };
        sockaddr_in peer{};
        alignas(cmsghdr) char control[CMSG_SPACE(sizeof(in_pktinfo))]{};
        msghdr message{};
        message.msg_name = &peer;
        message.msg_namelen = sizeof(peer);
        message.msg_iov = &data;
        message.msg_iovlen = 1;
        message.msg_control = control;
        message.msg_controllen = sizeof(control);
        const auto count = recvmsg(socket, &message, 0);
        if (count < 0) {
            if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
                stop();
            return;
        }
        const auto *header = CMSG_FIRSTHDR(&message);
        if ((message.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) || !header
            || header->cmsg_level != IPPROTO_IP || header->cmsg_type != IP_PKTINFO
            || header->cmsg_len < CMSG_LEN(sizeof(in_pktinfo)))
            continue;
        in_pktinfo route{};
        memcpy(&route, CMSG_DATA(header), sizeof(route));
        // Linux can deliver multicast joined by another socket on another link.
        if (route.ipi_spec_dst.s_addr != htonl(address))
            continue;
        const auto packet = QByteArray::fromRawData(bytes, int(count));
        const auto action = mdns::inspect(packet, address, established);
        if (action == mdns::Action::Conflict && peer.sin_port == htons(MDNS_PORT))
            return stop();
        if (action == mdns::Action::Ignore || action == mdns::Action::Conflict || !peer.sin_port)
            continue;
        const auto elapsed = lastAnswer.elapsed();
        if (peer.sin_port != htons(MDNS_PORT)) {
            const auto answer = mdns::legacyAnswer(packet, address);
            if (!answer.isEmpty())
                reply(socket, answer, peer, route);
        } else if (action == mdns::Action::Unicast && elapsed < 30000) {
            // A recent multicast already refreshed the other clients' caches.
            reply(socket, mdns::announcement(address), peer, route);
        } else {
            const auto delay = mdns::replyDelay(action, elapsed);
            if (!delay) {
                timer.stop();
                advance();
            } else if (!timer.isActive() || timer.remainingTime() > delay) {
                timer.start(delay);
            }
        }
    }
}

void Hostname::stop()
{
    if (socket < 0)
        return;
    timer.stop();
    if (notifier)
        notifier->setEnabled(false);
    if (established)
        multicast(mdns::announcement(address, true));
    ::close(socket); // Releases only this session's multicast membership.
    socket = -1;
    if (established) {
        established = false;
        changed(false);
    }
}

Hostname::~Hostname()
{
    stop();
}
#else
void Hostname::start(quint32, std::function<void(bool)>) { }

Hostname::~Hostname() = default;
#endif
} // namespace kobalt::library::transfer
