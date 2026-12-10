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
#include <memory>
#include <queue>
#include <vector>

#include "SubscribeContext.h"
#include <cstdio>
#include <string_view>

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

    // Split a command template into arguments, honouring single and
    // double quotes. Inside double quotes a backslash escapes the next
    // character (so \" yields a literal quote); inside single quotes a
    // backslash is kept verbatim, mirroring redis-cli. Quote characters
    // themselves are removed. This mirrors the splitting redis-cli
    // performs, and fixes commands such as
    // EVAL "redis.call('SET', KEYS[1], 1)" 1 aaa, whose quoted script
    // hiredis would otherwise split on every embedded space.
    static std::vector<std::string> splitCommand(const std::string &command)
    {
        std::vector<std::string> args;
        std::string current;
        bool inArg = false;
        enum class Quote
        {
            kNone,
            kSingle,
            kDouble
        } quote = Quote::kNone;
        for (size_t i = 0; i < command.size(); ++i)
        {
            const char c = command[i];
            if (quote == Quote::kDouble && c == '\\' && i + 1 < command.size())
            {
                current.push_back(command[++i]);
                continue;
            }
            if (c == '"' && quote != Quote::kSingle &&
                (quote == Quote::kDouble || !inArg))
            {
                quote = quote == Quote::kDouble ? Quote::kNone : Quote::kDouble;
                inArg = true;
                continue;
            }
            if (c == '\'' && quote != Quote::kDouble &&
                (quote == Quote::kSingle || !inArg))
            {
                quote = quote == Quote::kSingle ? Quote::kNone : Quote::kSingle;
                inArg = true;
                continue;
            }
            if ((c == ' ' || c == '\t' || c == '\r' || c == '\n') &&
                quote == Quote::kNone)
            {
                if (inArg)
                {
                    args.push_back(std::move(current));
                    current.clear();
                    inArg = false;
                }
                continue;
            }
            current.push_back(c);
            inArg = true;
        }
        if (quote != Quote::kNone)
        {
            throw RedisException(RedisErrorCode::kInternalError,
                                 "Unmatched quote in redis command");
        }
        if (inArg)
        {
            args.push_back(std::move(current));
        }
        return args;
    }

    // Format a command template with its variadic arguments into a RESP
    // encoded command. Placeholders (%s, %d, %b, ...) are substituted
    // hiredis-style; the remaining literal text is split into arguments
    // honouring quotes (see splitCommand). Formatted values are inserted
    // verbatim as single arguments and are never re-split.
    static std::string getFormattedCommand(const std::string &command,
                                           va_list ap) noexcept(false)
    {
        // Fast path: no placeholder, hand the template to hiredis as
        // before unless it contains a quote. hiredis splits on spaces
        // only, so a quoted argument would be broken apart.
        if (command.find('%') == std::string::npos &&
            command.find('"') == std::string::npos &&
            command.find('\'') == std::string::npos)
        {
            char *cmd{nullptr};
            auto len = redisvFormatCommand(&cmd, command.c_str(), ap);
            if (len == -1)
            {
                throw RedisException(RedisErrorCode::kInternalError,
                                     "Out of memory");
            }
            else if (len == -2)
            {
                throw RedisException(RedisErrorCode::kInternalError,
                                     "Invalid format string");
            }
            else if (len <= 0)
            {
                throw RedisException(RedisErrorCode::kInternalError,
                                     "Unknown format error");
            }
            std::string fullCommand{cmd, static_cast<size_t>(len)};
            redisFreeCommand(cmd);
            return fullCommand;
        }
        // General path: expand placeholders one by one. Each literal run
        // between placeholders is split honouring quotes; a quoted run
        // may span a placeholder, in which case it merges with the
        // substituted value into a single argument -- so the quote state
        // is carried across the whole template. The expanded arguments
        // are then encoded as RESP with redisFormatCommandArgv.
        //
        // Placeholder consumption mirrors hiredis redisvFormatCommand:
        // %s takes a const char *, %b takes (const char *, size_t),
        // integer conversions take int/unsigned int/long/long long
        // according to their length modifier (hh/h promote to int) and
        // floating conversions take a double. The literal format of
        // each numeric placeholder (flags, width, precision) is kept
        // and fed to snprintf.
        std::vector<std::string> args;
        std::string current;
        bool inArg = false;
        auto flushArg = [&]() {
            if (inArg)
            {
                args.push_back(std::move(current));
                current.clear();
                inArg = false;
            }
        };
        auto appendText = [&](const std::string &text) {
            current += text;
            inArg = true;
        };
        enum class Quote
        {
            kNone,
            kSingle,
            kDouble
        } quote = Quote::kNone;
        auto pushValue = [&](const std::string &text) {
            // hiredis appends every placeholder to the current
            // argument and only a literal space ends it, so adjacent
            // placeholders merge into ONE argument ("%s %s%d" has two
            // arguments) and a placeholder glued to literal text is
            // part of that argument. Keep inArg set so a following
            // placeholder merges too.
            if (inArg)
            {
                appendText(text);
            }
            else
            {
                current = text;
                inArg = true;
            }
        };
        size_t i = 0;
        while (i < command.size())
        {
            const char c = command[i];
            if (c == '%' && i + 1 < command.size())
            {
                const char spec = command[i + 1];
                if (spec == '%')
                {
                    appendText("%");
                    i += 2;
                    continue;
                }
                if (spec == 's' || spec == 'b')
                {
                    const char *str = va_arg(ap, const char *);
                    if (spec == 's')
                    {
                        pushValue(str ? str : "");
                    }
                    else
                    {
                        const size_t len = va_arg(ap, size_t);
                        pushValue(str ? std::string(str, len) : "");
                    }
                    i += 2;
                    continue;
                }
                // Numeric placeholder: flags, width and precision are
                // validated the way hiredis validates them.
                size_t j = i + 1;
                while (j < command.size() &&
                       (command[j] == '#' || command[j] == '0' ||
                        command[j] == '-' || command[j] == '+' ||
                        command[j] == ' '))
                {
                    ++j;
                }
                while (j < command.size() && command[j] >= '0' &&
                       command[j] <= '9')
                {
                    ++j;
                }
                if (j < command.size() && command[j] == '.')
                {
                    ++j;
                    while (j < command.size() && command[j] >= '0' &&
                           command[j] <= '9')
                    {
                        ++j;
                    }
                }
                if (j >= command.size())
                {
                    throw RedisException(RedisErrorCode::kInternalError,
                                         "Invalid format string");
                }
                // hiredis order: flags, width, precision, THEN an
                // optional length modifier (hh/h/l/ll), then the
                // conversion specifier. Peek the modifier first and
                // keep the conversion position for the snprintf
                // format below.
                size_t convPos = j;
                enum class Len
                {
                    kNone,
                    kShort,
                    kLong,
                    kLongLong
                } lenKind = Len::kNone;
                if (convPos + 1 < command.size() &&
                    command[convPos] == 'h' && command[convPos + 1] == 'h')
                {
                    lenKind = Len::kShort;
                    convPos += 2;
                }
                else if (convPos < command.size() && command[convPos] == 'h')
                {
                    lenKind = Len::kShort;
                    convPos += 1;
                }
                else if (convPos + 1 < command.size() &&
                         command[convPos] == 'l' && command[convPos + 1] == 'l')
                {
                    lenKind = Len::kLongLong;
                    convPos += 2;
                }
                else if (convPos < command.size() && command[convPos] == 'l')
                {
                    lenKind = Len::kLong;
                    convPos += 1;
                }
                if (convPos >= command.size())
                {
                    throw RedisException(RedisErrorCode::kInternalError,
                                         "Invalid format string");
                }
                static constexpr char kIntSpecs[] = "diouxX";
                const bool isInt = std::string_view(kIntSpecs).find(
                                       command[convPos]) !=
                                   std::string_view::npos;
                const bool isFloat =
                    lenKind == Len::kNone &&
                    std::string_view("eEfFgGaA").find(command[convPos]) !=
                        std::string_view::npos;
                if (!isInt && !isFloat)
                {
                    throw RedisException(RedisErrorCode::kInternalError,
                                         "Invalid format string");
                }
                const char conv = command[convPos];
                const std::string fmt = command.substr(i, convPos + 1 - i);
                // Size the buffer from the field width: %128d must
                // not overflow a fixed buffer (hiredis uses
                // sdscatvprintf, which grows as needed). Precision
                // is bounded by the same scan.
                size_t bufSize = 64;
                size_t fieldWidth = 0;
                for (size_t k = i + 1; k < convPos; ++k)
                {
                    if (command[k] >= '0' && command[k] <= '9')
                    {
                        fieldWidth = fieldWidth * 10 +
                                     static_cast<size_t>(command[k] - '0');
                    }
                }
                bufSize += fieldWidth;
                std::vector<char> buffer(bufSize);
                int produced = -1;
                if (isFloat)
                {
                    const double v = va_arg(ap, double);
                    produced =
                        std::snprintf(buffer.data(), buffer.size(), fmt.c_str(), v);
                }
                else if (conv == 'd' || conv == 'i')
                {
                    if (lenKind == Len::kLongLong)
                    {
                        const long long v = va_arg(ap, long long);
                        produced = std::snprintf(buffer.data(),
                                                 buffer.size(),
                                                 fmt.c_str(),
                                                 v);
                    }
                    else if (lenKind == Len::kLong)
                    {
                        const long v = va_arg(ap, long);
                        produced = std::snprintf(buffer.data(),
                                                 buffer.size(),
                                                 fmt.c_str(),
                                                 v);
                    }
                    else
                    {
                        const int v = va_arg(ap, int);
                        produced = std::snprintf(buffer.data(),
                                                 buffer.size(),
                                                 fmt.c_str(),
                                                 v);
                    }
                }
                else
                {
                    if (lenKind == Len::kLongLong)
                    {
                        const unsigned long long v =
                            va_arg(ap, unsigned long long);
                        produced = std::snprintf(buffer.data(),
                                                 buffer.size(),
                                                 fmt.c_str(),
                                                 v);
                    }
                    else if (lenKind == Len::kLong)
                    {
                        const unsigned long v = va_arg(ap, unsigned long);
                        produced = std::snprintf(buffer.data(),
                                                 buffer.size(),
                                                 fmt.c_str(),
                                                 v);
                    }
                    else
                    {
                        const unsigned int v = va_arg(ap, unsigned int);
                        produced = std::snprintf(buffer.data(),
                                                 buffer.size(),
                                                 fmt.c_str(),
                                                 v);
                    }
                }
                if (produced < 0 ||
                    static_cast<size_t>(produced) >= buffer.size())
                {
                    throw RedisException(RedisErrorCode::kInternalError,
                                         "Unknown format error");
                }
                pushValue(std::string(buffer.data(),
                                      static_cast<size_t>(produced)));
                i = convPos + 1;
                continue;
            }
            if (quote == Quote::kDouble && c == '\\' && i + 1 < command.size())
            {
                current.push_back(command[++i]);
                inArg = true;
                ++i;
                continue;
            }
            if (c == '"' && quote != Quote::kSingle &&
                (quote == Quote::kDouble || !inArg))
            {
                quote = quote == Quote::kDouble ? Quote::kNone : Quote::kDouble;
                inArg = true;
                ++i;
                continue;
            }
            if (c == '\'' && quote != Quote::kDouble &&
                (quote == Quote::kSingle || !inArg))
            {
                quote = quote == Quote::kSingle ? Quote::kNone : Quote::kSingle;
                inArg = true;
                ++i;
                continue;
            }
            if ((c == ' ' || c == '\t' || c == '\r' || c == '\n') &&
                quote == Quote::kNone)
            {
                flushArg();
                ++i;
                continue;
            }
            current.push_back(c);
            inArg = true;
            ++i;
        }
        if (quote != Quote::kNone)
        {
            throw RedisException(RedisErrorCode::kInternalError,
                                 "Unmatched quote in redis command");
        }
        flushArg();
        if (args.empty())
        {
            throw RedisException(RedisErrorCode::kInternalError,
                                 "Unknown format error");
        }
        std::vector<const char *> argv;
        std::vector<size_t> argvlen;
        argv.reserve(args.size());
        argvlen.reserve(args.size());
        for (const auto &arg : args)
        {
            argv.push_back(arg.data());
            argvlen.push_back(arg.size());
        }
        char *cmd{nullptr};
        auto len = redisFormatCommandArgv(&cmd,
                                          static_cast<int>(args.size()),
                                          argv.data(),
                                          argvlen.data());
        if (len == -1)
        {
            throw RedisException(RedisErrorCode::kInternalError,
                                 "Out of memory");
        }
        else if (len <= 0)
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
