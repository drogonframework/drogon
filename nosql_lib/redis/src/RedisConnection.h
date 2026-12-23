/**
 *
 *  @file RedisConnection.h
 *  @author An Tao
 *
 *  Copyright 2018, An Tao.  All rights reserved.
 *  https://github.com/an-tao/drogon
 *  Use of this source code is governed by a MIT license
 *  that can be found in the License file.
 *
 *  Drogon
 *
 */

#pragma once
#include <string>
#include <drogon/nosql/RedisException.h>
#include <drogon/nosql/RedisResult.h>
#include <drogon/utils/Utilities.h>
#include <trantor/utils/NonCopyable.h>
#include <trantor/net/InetAddress.h>
#include <trantor/net/EventLoop.h>
#include <trantor/net/Channel.h>
#include <trantor/net/Resolver.h>
#include <hiredis/async.h>
#include <hiredis/hiredis.h>
#include <cstddef>
#include <cstring>
#include <memory>
#include <queue>
#include <vector>

#include "SubscribeContext.h"

namespace drogon
{
namespace nosql
{
enum class ConnectStatus
{
    kNone = 0,
    kConnecting,
    kConnected,
    kEnd
};

class RedisConnection : public trantor::NonCopyable,
                        public std::enable_shared_from_this<RedisConnection>
{
  public:
    RedisConnection(const trantor::InetAddress &serverAddress,
                    const std::string &hostname,
                    const std::string &username,
                    const std::string &password,
                    unsigned int db,
                    trantor::EventLoop *loop);

    void setConnectCallback(
        const std::function<void(std::shared_ptr<RedisConnection> &&)>
            &callback)
    {
        connectCallback_ = callback;
    }

    void setDisconnectCallback(
        const std::function<void(std::shared_ptr<RedisConnection> &&)>
            &callback)
    {
        disconnectCallback_ = callback;
    }

    void setIdleCallback(
        const std::function<void(const std::shared_ptr<RedisConnection> &)>
            &callback)
    {
        idleCallback_ = callback;
    }

    static std::string getFormattedCommand(const std::string &command,
                                           va_list ap) noexcept(false)
    {
        // Parse the command into argv, honoring quoted segments, then
        // build the RESP request with redisFormatCommandArgv().
        //
        // hiredis's redisvFormatCommand splits on every space and keeps
        // the quote characters, so `EVAL "redis.call('SET', KEYS[1], 1)"
        // 1 aaa` was sent as several broken arguments (#2587). Here,
        // double- and single-quoted segments stay one argument, with
        // backslash escapes processed inside quotes (\n, \r, \t and
        // \\x for any other x). Supported format specifiers are %s, %b
        // and %%; anything else is an invalid format string.
        std::vector<std::string> argv;
        std::vector<size_t> argvlen;
        std::string current;
        bool argStarted = false;
        auto flushArg = [&]() {
            if (argStarted)
            {
                argv.push_back(current);
                argvlen.push_back(current.size());
                current.clear();
                argStarted = false;
            }
        };
        auto invalidFormat = []() {
            throw RedisException(RedisErrorCode::kInternalError,
                                 "Invalid format string");
        };
        for (size_t i = 0; i < command.size(); ++i)
        {
            const char c = command[i];
            if (c == '"' || c == '\'')
            {
                const char quote = c;
                argStarted = true;
                ++i;
                while (i < command.size() && command[i] != quote)
                {
                    if (command[i] == '\\' && i + 1 < command.size())
                    {
                        ++i;
                        switch (command[i])
                        {
                            case 'n': current.push_back('\n'); break;
                            case 'r': current.push_back('\r'); break;
                            case 't': current.push_back('\t'); break;
                            default: current.push_back(command[i]); break;
                        }
                    }
                    else
                    {
                        current.push_back(command[i]);
                    }
                    ++i;
                }
            }
            else if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
            {
                flushArg();
            }
            else if (c == '%')
            {
                ++i;
                if (i >= command.size())
                {
                    invalidFormat();
                }
                const char spec = command[i];
                if (spec == '%')
                {
                    current.push_back('%');
                    argStarted = true;
                }
                else if (spec == 's')
                {
                    const char *value = va_arg(ap, const char *);
                    if (!value)
                    {
                        invalidFormat();
                    }
                    current.append(value);
                    argStarted = true;
                }
                else if (spec == 'b')
                {
                    const char *value = va_arg(ap, const char *);
                    const size_t len = va_arg(ap, size_t);
                    if (!value)
                    {
                        invalidFormat();
                    }
                    current.append(value, len);
                    argStarted = true;
                }
                else
                {
                    invalidFormat();
                }
            }
            else
            {
                current.push_back(c);
                argStarted = true;
            }
        }
        flushArg();
        if (argv.empty())
        {
            invalidFormat();
        }
        std::vector<const char *> argvPtrs;
        argvPtrs.reserve(argv.size());
        for (const auto &arg : argv)
        {
            argvPtrs.push_back(arg.data());
        }
        char *cmd = nullptr;
        const long long len = redisFormatCommandArgv(
            &cmd,
            static_cast<int>(argv.size()),
            argvPtrs.data(),
            argvlen.data());
        if (len == -1)
        {
            throw RedisException(RedisErrorCode::kInternalError,
                                 "Out of memory");
        }
        if (len <= 0)
        {
            throw RedisException(RedisErrorCode::kInternalError,
                                 "Unknown format error");
        }
        std::string fullCommand{cmd, static_cast<size_t>(len)};
        redisFreeCommand(cmd);
        return fullCommand;
    }

    void sendFormattedCommand(std::string &&command,
                              RedisResultCallback &&resultCallback,
                              RedisExceptionCallback &&exceptionCallback)
    {
        if (loop_->isInLoopThread())
        {
            sendCommandInLoop(command,
                              std::move(resultCallback),
                              std::move(exceptionCallback));
        }
        else
        {
            loop_->queueInLoop(
                [this,
                 callback = std::move(resultCallback),
                 exceptionCallback = std::move(exceptionCallback),
                 command = std::move(command)]() mutable {
                    sendCommandInLoop(command,
                                      std::move(callback),
                                      std::move(exceptionCallback));
                });
        }
    }

    void sendvCommand(const std::string &command,
                      RedisResultCallback &&resultCallback,
                      RedisExceptionCallback &&exceptionCallback,
                      va_list ap)
    {
        LOG_TRACE << "redis command: " << command;
        try
        {
            auto fullCommand = getFormattedCommand(command, ap);
            if (loop_->isInLoopThread())
            {
                sendCommandInLoop(fullCommand,
                                  std::move(resultCallback),
                                  std::move(exceptionCallback));
            }
            else
            {
                loop_->queueInLoop(
                    [this,
                     callback = std::move(resultCallback),
                     exceptionCallback = std::move(exceptionCallback),
                     fullCommand = std::move(fullCommand)]() mutable {
                        sendCommandInLoop(fullCommand,
                                          std::move(callback),
                                          std::move(exceptionCallback));
                    });
            }
        }
        catch (const RedisException &err)
        {
            exceptionCallback(err);
        }
    }

    void sendSubscribe(const std::shared_ptr<SubscribeContext> &subCtx);
    void sendUnsubscribe(const std::shared_ptr<SubscribeContext> &subCtx);

    ~RedisConnection()
    {
        LOG_TRACE << (int)status_;
        if (redisContext_ && status_ != ConnectStatus::kEnd)
            redisAsyncDisconnect(redisContext_);
    }

    void disconnect();

    void sendCommand(RedisResultCallback &&resultCallback,
                     RedisExceptionCallback &&exceptionCallback,
                     std::string command,
                     ...)
    {
        va_list args;
        va_start(args, command);
        sendvCommand(command,
                     std::move(resultCallback),
                     std::move(exceptionCallback),
                     args);
        va_end(args);
    }

    trantor::EventLoop *getLoop() const
    {
        return loop_;
    }

  private:
    redisAsyncContext *redisContext_{nullptr};
    const trantor::InetAddress serverAddr_;
    const std::string hostname_;
    std::shared_ptr<trantor::Resolver> resolver_;
    const std::string username_;
    const std::string password_;
    const unsigned int db_;
    trantor::EventLoop *loop_{nullptr};
    std::unique_ptr<trantor::Channel> channel_{nullptr};
    std::function<void(std::shared_ptr<RedisConnection> &&)> connectCallback_;
    std::function<void(std::shared_ptr<RedisConnection> &&)>
        disconnectCallback_;
    std::function<void(const std::shared_ptr<RedisConnection> &)> idleCallback_;
    std::queue<RedisResultCallback> resultCallbacks_;
    std::queue<RedisExceptionCallback> exceptionCallbacks_;
    ConnectStatus status_{ConnectStatus::kNone};
    bool unhandledErrorLogged_{false};

    // used to keep the lifetime of context object
    std::unordered_map<unsigned long long, std::shared_ptr<SubscribeContext>>
        subContexts_;

    void startConnectionInLoop();
    void connectWithResolvedIp(const std::string &ip);
    static void addWrite(void *userData);
    static void delWrite(void *userData);
    static void addRead(void *userData);
    static void delRead(void *userData);
    static void cleanup(void *userData);
    void handleRedisRead();
    void handleRedisWrite();
    void handleRedisError();
    void handleResult(redisReply *result);
    void sendCommandInLoop(const std::string &command,
                           RedisResultCallback &&resultCallback,
                           RedisExceptionCallback &&exceptionCallback);
    void sendSubscribeInLoop(const std::shared_ptr<SubscribeContext> &subCtx);
    void sendUnsubscribeInLoop(const std::shared_ptr<SubscribeContext> &subCtx);
    void handleSubscribeResult(redisReply *result, SubscribeContext *subCtx);

    void handleDisconnect();
};

using RedisConnectionPtr = std::shared_ptr<RedisConnection>;
}  // namespace nosql
}  // namespace drogon
