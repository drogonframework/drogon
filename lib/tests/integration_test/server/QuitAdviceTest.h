#pragma once

/**
 *
 *  QuitAdviceTest.h
 *
 */

#include <drogon/plugins/Plugin.h>
using namespace drogon;

class QuitAdviceTest : public Plugin<QuitAdviceTest>
{
  public:
    QuitAdviceTest()
    {
    }

    void initAndStart(const Json::Value &config) override;
    void shutdown() override;

    static void onQuitAdviced();

  private:
    /// Tracks if quit advice runs and runs exactly once
    static bool wasExecuted_;
};
