#pragma once

#include "fmm/FmmClient.h"
#include <QDeadlineTimer>
#include <functional>
#include <memory>

class QTemporaryDir;
namespace p1::algorithms {

struct ResidentReply { FmmStatus status; QString message; };

// Create after QApplication and before the window owning the navigation workflow.
class ResidentFmmExitDrain {
public:
    ~ResidentFmmExitDrain();
};

class ResidentFmmSession {
public:
    struct State;
    class Transaction {
    public:
        ResidentReply exchange(const FmmConfig&, const QString& input, const QString& output,
                               double radius, double sigma, std::shared_ptr<QTemporaryDir>);
        void invalidate();
        QString windowTemplate() const;
        const QDeadlineTimer& deadline() const { return deadline_; }
        bool needsResourceAudit(const FmmConfig&);
        bool resourcesUnchanged(const FmmConfig&) const;
    private:
        friend class ResidentFmmSession;
        Transaction(std::shared_ptr<State>, QDeadlineTimer, FmmCancellation);
        std::shared_ptr<State> owner_;
        QDeadlineTimer deadline_;
        FmmCancellation cancel_;
        bool attempted_ = false;
        bool invalidate_ = false;
        QByteArray resourceEpoch_;
    };

    ResidentFmmSession(QString executable, const FmmConfig& config);
    ~ResidentFmmSession();
    FmmResult transact(const FmmConfig&, const FmmCancellation&,
                       const std::function<FmmResult(Transaction&)>&);
    void invalidate() noexcept;
    void retire() noexcept;
private:
    std::shared_ptr<State> state_;
};

FmmResult runFmmResident(const FmmConfig&, const std::vector<FmmPoint>&, const FmmCancellation&,
                         const FmmAuditRequest&, const FmmWindowParameters&, ResidentFmmSession&);
}
