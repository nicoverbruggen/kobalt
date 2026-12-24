#include <QCoreApplication>

// The bootstrap polls this export after loading the verified reader image.
extern "C" Q_DECL_EXPORT bool kobaltCoreReady()
{
    // A core that refuses to start stays unready. The bootstrap stops asking
    // after 120 checks, and the event loop ends once it has handled the last.
    if (qEnvironmentVariableIsSet("KOBALT_TEST_RESTORED")
        && !qgetenv("KOBALT_TRIAL_TOKEN").isEmpty())
        qFatal("Restored release received the failed installation token");
    static int checks = 0;
    const bool refuses = qEnvironmentVariableIsSet("KOBALT_TEST_CORE_REFUSES");
    if (!refuses || ++checks == 120)
        QCoreApplication::quit();
    return !refuses;
}
