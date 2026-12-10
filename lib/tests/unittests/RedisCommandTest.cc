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

    // A quote only opens at an argument boundary (hiredis parity,
    // see maintainer review on PR #2690): mid-token quotes are
    // literal data. This is what lets O'Reilly pass through above.
    CHECK((decodeResp(formatRedisCommand("set a\"b c\"d e")) ==
           std::vector<std::string>{"set", "a\"b", "c\"d", "e"}));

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

// Maintainer regressions (PR #2690 review): hiredis semantics must
    // be preserved for the existing formatting API.

    // Adjacent placeholders merge into one argument, as hiredis does:
    // "publish %s %s%d" is PUBLISH <channel> <message><n>, exactly as
    // redis_subscriber_test.cc relies on.
    CHECK((decodeResp(formatRedisCommand("publish %s %s%d",
                                          "test_sub",
                                          "drogon",
                                          11)) ==
           std::vector<std::string>{"publish", "test_sub", "drogon11"}));
    CHECK((decodeResp(formatRedisCommand("publish %s %s%s",
                                          "chan", "dro", "gon")) ==
           std::vector<std::string>{"publish", "chan", "drogon"}));
    // A placeholder glued to literal text is one argument too.
    CHECK((decodeResp(formatRedisCommand("set %s%d", "k", 7)) ==
           std::vector<std::string>{"set", "k7"}));

    // %lld / %128d worked under hiredis and must keep working.
    CHECK((decodeResp(formatRedisCommand("set %s %lld",
                                          "k",
                                          static_cast<long long>(42))) ==
           std::vector<std::string>{"set", "k", "42"}));
    {
        // %128d pads to width 128 with spaces.
        auto args = decodeResp(formatRedisCommand("set %s %128d", "k", 42));
        REQUIRE(args.size() == 3);
        CHECK(args[2] == std::string(126, ' ') + "42");
    }
    CHECK((decodeResp(formatRedisCommand("set %s %128lld",
                                          "k",
                                          static_cast<long long>(7))) ==
           std::vector<std::string>{"set", "k", std::string(127, ' ') + "7"}));

    // An apostrophe inside a bare unquoted argument is literal data,
    // not a quote opener (hiredis parity): O'Reilly passes through.
    CHECK((decodeResp(formatRedisCommand("set %s O'Reilly", "k")) ==
           std::vector<std::string>{"set", "k", "O'Reilly"}));
    CHECK((RedisConnection::splitCommand("set key O'Reilly") ==
           std::vector<std::string>{"set", "key", "O'Reilly"}));

    // Documented EVAL pattern (maintainer suggestion): script passed
    // as a placeholder works even with spaces/quotes in the script,
    // because placeholder values are never re-split.
    CHECK((decodeResp(formatRedisCommand(
               "EVAL %s 1 %s", "redis.call('SET', KEYS[1], 'a b')", "aaa")) ==
           std::vector<std::string>{
               "EVAL", "redis.call('SET', KEYS[1], 'a b')", "1", "aaa"}));

    // Unterminated quotes are rejected instead of silently mangling
    // the command.
    CHECK_THROWS_AS(formatRedisCommand("set \"unterminated"),
                    drogon::nosql::RedisException);
    CHECK_THROWS_AS(RedisConnection::splitCommand("set 'unterminated"),
                    drogon::nosql::RedisException);
}
