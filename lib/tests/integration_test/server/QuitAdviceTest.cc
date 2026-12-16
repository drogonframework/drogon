/**
 *
 *  QuitAdviceTest.cc
 *
 */

#include "QuitAdviceTest.h"

bool QuitAdviceTest::wasExecuted_ = false;

void QuitAdviceTest::initAndStart(const Json::Value &config)
{
}

void QuitAdviceTest::shutdown()
{
    // Ensure quit advice ran at all
    if (!wasExecuted_)
        throw std::runtime_error("Quit advice did not run!");
}

void QuitAdviceTest::onQuitAdviced()
{
    // Ensure quit advice only ran once
    if (wasExecuted_)
        throw std::runtime_error("Quit advice ran twice!");
    wasExecuted_ = true;
}
