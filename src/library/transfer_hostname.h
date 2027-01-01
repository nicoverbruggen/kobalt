#pragma once
#include <QByteArray>
#include <QElapsedTimer>
#include <QSocketNotifier>
#include <QTimer>
#include <functional>
#include <memory>

namespace kobalt::library::transfer {
// A single unique IPv4 record. No service enumeration, PIN or session token.
namespace mdns {
enum class Action { Ignore, Answer, Unicast, Defend, Conflict };
int replyDelay(Action action, qint64 elapsed);
QByteArray probe(quint32 address);
QByteArray announcement(quint32 address, bool goodbye = false);
QByteArray legacyAnswer(const QByteArray &question, quint32 address);
Action inspect(const QByteArray &packet, quint32 address, bool established);
} // namespace mdns

// Owned by the HTTP worker. Discovery can fail or stop independently.
class Hostname
{
public:
    void start(quint32 address, std::function<void(bool)> changed);
    ~Hostname();

private:
    void advance();
    void receive();
    bool multicast(const QByteArray &packet);
    void stop();

    int socket = -1;
    quint32 address = 0;
    int probes = 0;
    bool established = false;
    QTimer timer;
    QElapsedTimer lastAnswer;
    std::unique_ptr<QSocketNotifier> notifier;
    std::function<void(bool)> changed;
};
} // namespace kobalt::library::transfer
