#pragma once

#include <launch/LaunchStep.h>

class LocalFilesCheck : public LaunchStep {
    Q_OBJECT
   public:
    explicit LocalFilesCheck(LaunchTask* parent) : LaunchStep(parent) {}
    void executeTask() override;
    bool canAbort() const override { return false; }
    bool abort() override { return false; }
};
