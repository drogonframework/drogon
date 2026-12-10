#include <drogon/drogon_test.h>
#include "../../../nosql_lib/redis/src/RedisConnection.h"
#include <string>
#include <vector>

using namespace drogon;

// Format a command template the way RedisClient::execCommand* does, by
// forwarding the variadic list to RedisConnection::getFormattedCommand.
static std::string formatRedisCommand(std::string command, ...)
{
    va_list ap;
    va_start(ap, command);
    auto formatted =
        drogon::nosql::RedisConnection::getFormattedCommand(command, ap);
    va_end(ap);
    return formatted;
}

// Decode a RESP multi-bulk command into its arguments.
static std::vector<std::string> decodeResp(const std::string &command)
{
    std::vector<std::string> args;
    size_t pos = 0;
    auto readLine = [&]() {
        auto end = command.find("\r\n", pos);
        auto line = command.substr(pos, end - pos);
        pos = end + 2;
        return line;
    };
    if (command.empty() || command[0] != '*')
    {
        return args;
    }
    ++pos;
    const size_t count = std::stoul(readLine());
    for (size_t i = 0; i < count; ++i)
    {
        if (pos >= command.size() || command[pos] != '$')
        {
            break;
        }
        ++pos;
        const size_t len = std::stoul(readLine());
        args.push_back(command.substr(pos, len));
        pos += len + 2;  // payload + trailing CRLF
    }
    return args;
}

DROGON_TEST(RedisCommandQuoting)
{
    using drogon::nosql::RedisConnection;

    // Issue #2587: a double-quoted EVAL script must stay a single
    // argument instead of being split on its embedded spaces.
    CHECK((decodeResp(formatRedisCommand(
               "EVAL \"redis.call('SET', KEYS[1], 1)\" 1 aaa")) ==
           std::vector<std::string>{
               "EVAL", "redis.call('SET', KEYS[1], 1)", "1", "aaa"}));

    // Single quotes group too, and the quotes themselves are removed.
    CHECK((decodeResp(formatRedisCommand("echo 'a b' c")) ==
           std::vector<std::string>{"echo", "a b", "c"}));

    // A backslash-escaped quote inside double quotes is literal.
    CHECK((decodeResp(formatRedisCommand("set \"a\\\"b\" x")) ==
           std::vector<std::string>{"set", "a\"b", "x"}));

    // An empty quoted argument is preserved.
    CHECK((decodeResp(formatRedisCommand("echo \"\" x")) ==
           std::vector<std::string>{"echo", "", "x"}));

    // Quoted and unquoted runs glue into one argument.
    CHECK((decodeResp(formatRedisCommand("set a\"b c\"d e")) ==
           std::vector<std::string>{"set", "ab cd", "e"}));

    // Placeholders keep working, quoted or not.
    CHECK((decodeResp(formatRedisCommand("set %s \"%s\"", "k", "v v")) ==
           std::vector<std::string>{"set", "k", "v v"}));
    CHECK((decodeResp(formatRedisCommand("incrby %s %d", "counter", 5)) ==
           std::vector<std::string>{"incrby", "counter", "5"}));
    CHECK((decodeResp(formatRedisCommand(
               "set %s %b", "k", "a b", static_cast<size_t>(3))) ==
           std::vector<std::string>{"set", "k", "a b"}));
    CHECK((decodeResp(formatRedisCommand("echo 100%%")) ==
           std::vector<std::string>{"echo", "100%"}));

    // Plain commands without quotes use the hiredis fast path unchanged.
    CHECK((decodeResp(formatRedisCommand("ping")) ==
           std::vector<std::string>{"ping"}));
    CHECK((decodeResp(formatRedisCommand("get %s", "key")) ==
           std::vector<std::string>{"get", "key"}));

    // The quote-aware splitter on its own.
    CHECK((RedisConnection::splitCommand(
               "EVAL \"redis.call('SET', KEYS[1], 1)\" 1 aaa") ==
           std::vector<std::string>{
               "EVAL", "redis.call('SET', KEYS[1], 1)", "1", "aaa"}));
    CHECK((RedisConnection::splitCommand("echo 'a b' c") ==
           std::vector<std::string>{"echo", "a b", "c"}));
    CHECK((RedisConnection::splitCommand("   ping   ") ==
           std::vector<std::string>{"ping"}));
    CHECK((RedisConnection::splitCommand("").empty()));

    // Unterminated quotes are rejected instead of silently mangling
    // the command.
    CHECK_THROWS_AS(formatRedisCommand("set \"unterminated"),
                    drogon::nosql::RedisException);
    CHECK_THROWS_AS(RedisConnection::splitCommand("set 'unterminated"),
                    drogon::nosql::RedisException);
}
