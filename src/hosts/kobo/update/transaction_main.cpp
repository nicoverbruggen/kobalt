#include "transaction.h"
#include <QCoreApplication>
#include <QStringList>
#include <cstdio>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() < 3 || args.size() > 4)
        return 1;
    using namespace kobalt::update;
    Operation op;
    if (args[1] == "check")
        op = Operation::Check;
    else if (args[1] == "update")
        op = Operation::Update;
    else if (args[1] == "start")
        op = Operation::Start;
    else if (args[1] == "accept")
        op = Operation::Accept;
    else if (args[1] == "recover")
        op = Operation::Recover;
    else if (args[1] == "prepare")
        op = Operation::Prepare;
    else if (args[1] == "finish-migration")
        op = Operation::FinishMigration;
    else
        return 1;
    if (op != Operation::Update && (op == Operation::Accept) != (args.size() == 4))
        return 1;
    const auto channel = hasTrialApi() ? kobalt::UpdateChannel::Trial : kobalt::UpdateChannel::Beta;
    const auto result = transact(args[2], op, args.value(3), {}, {}, channel);
    switch (result.state) {
    case State::StorageFailed:
        std::fputs("Storage check failed\n", stderr);
        return 1;
    case State::NoSpace:
        std::fputs("Not enough space for update\n", stderr);
        return 1;
    case State::RecoveryRequired:
        std::fputs("Installation interrupted, automatic restart withheld\n", stderr);
        return 1;
    case State::Failed:
        std::fprintf(stderr, "%s\n", qPrintable(result.detail));
        return 1;
    case State::Current:
        std::puts("current");
        break;
    case State::Available:
        std::printf("available %s %s %s\n", qPrintable(result.detail), "restart",
                    qPrintable(result.releaseId));
        break;
    case State::Recovered:
        std::puts("recovered");
        break;
    case State::Trial:
        std::printf("trial %s\n", qPrintable(result.detail));
        break;
    case State::Restart:
        std::printf("restart %s\n", qPrintable(result.detail));
        break;
    case State::Done:
        break;
    }
    return 0;
}
