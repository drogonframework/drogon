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
    CHECK(
        (decodeResp(
             formatRedisCommand("publish %s %s%d", "test_sub", "drogon", 11)) ==
         std::vector<std::string>{"publish", "test_sub", "drogon11"}));
    CHECK((decodeResp(
               formatRedisCommand("publish %s %s%s", "chan", "dro", "gon")) ==
           std::vector<std::string>{"publish", "chan", "drogon"}));
    // A placeholder glued to literal text is one argument too.
    CHECK((decodeResp(formatRedisCommand("set %s%d", "k", 7)) ==
           std::vector<std::string>{"set", "k7"}));

    // %lld / %128d worked under hiredis and must keep working.
    CHECK((decodeResp(formatRedisCommand(
               "set %s %lld", "k", static_cast<long long>(42))) ==
           std::vector<std::string>{"set", "k", "42"}));
    {
        // %128d pads to width 128 with spaces.
        auto args = decodeResp(formatRedisCommand("set %s %128d", "k", 42));
        REQUIRE(args.size() == 3);
        CHECK(args[2] == std::string(126, ' ') + "42");
    }
    CHECK((decodeResp(formatRedisCommand(
               "set %s %128lld", "k", static_cast<long long>(7))) ==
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

    // Tightening (deep review of PR #2690): only a literal space
    // separates arguments, exactly as hiredis does. Tabs/newlines
    // inside a template stay inside the argument on both the
    // general path (placeholder present) and splitCommand.
    CHECK((decodeResp(formatRedisCommand("set %s\tvalue", "k")) ==
           std::vector<std::string>{"set", "k\tvalue"}));
    CHECK((RedisConnection::splitCommand("set k\ta") ==
           std::vector<std::string>{"set", "k\ta"}));

    // A quote glued to a placeholder value must not open a quoted
    // segment (it is literal data, so the space still splits).
    // A quoted segment glued to following bare text concatenates
    // into the same argument (shell/redis-cli behaviour), with
    // the quote characters removed.
    CHECK((decodeResp(formatRedisCommand("echo %s\"x y\"", "pre")) ==
           std::vector<std::string>{"echo", "pre\"x", "y\""}));
    CHECK((decodeResp(formatRedisCommand("set \"a\"b x")) ==
           std::vector<std::string>{"set", "ab", "x"}));
    CHECK((RedisConnection::splitCommand("echo \"a\"b") ==
           std::vector<std::string>{"echo", "ab"}));

    // Numeric formatting: precision alone sizes the buffer
    // (%.200d), and float output larger than width+64 grows
    // instead of throwing (%.200f, huge %f).
    CHECK((decodeResp(formatRedisCommand("echo %.200d", 42)) ==
           std::vector<std::string>{"echo", std::string(198, '0') + "42"}));
    {
        auto args = decodeResp(formatRedisCommand("echo %.200f", 1.5));
        REQUIRE(args.size() == 2);
        CHECK(args[1].size() == 202);
    }
    {
        auto args = decodeResp(formatRedisCommand("echo %f", 1e300));
        REQUIRE(args.size() == 2);
        CHECK(args[1].size() > 300);
    }
    // Width/precision that overflow int are rejected, not wrapped
    // into a silent width-0 or a huge allocation.
    CHECK_THROWS_AS(formatRedisCommand("echo %99999999999999999999d", 1),
                    drogon::nosql::RedisException);
    CHECK_THROWS_AS(formatRedisCommand("echo %4294967296d", 1),
                    drogon::nosql::RedisException);
}
