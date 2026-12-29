#pragma once
#include <QObject>
#include <QThreadPool>
#include <utility>

namespace netscope::gui {

// One FIFO per window. The worker never waits for the UI. A window can drain
// writes on shutdown even when the application event loop has already stopped.
class LocalTasks {
public:
    explicit LocalTasks(QObject* owner) : owner_(owner) { pool_.setMaxThreadCount(1); }

    template<class Work, class Finished>
    void submit(Work work, Finished finished) {
        pool_.start([owner = owner_, work = std::move(work), finished = std::move(finished)]() mutable {
            auto result = work();
            QMetaObject::invokeMethod(owner, [finished = std::move(finished),
                                              result = std::move(result)]() mutable {
                finished(std::move(result));
            }, Qt::QueuedConnection);
        });
    }

    void drain() { pool_.waitForDone(); }

private:
    QObject* owner_;
    QThreadPool pool_;
};

} // namespace netscope::gui
