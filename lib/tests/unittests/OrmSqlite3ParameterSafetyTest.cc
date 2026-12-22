#include <drogon/drogon_test.h>
#include <drogon/orm/DbClient.h>
#include <drogon/orm/Exception.h>
#include <filesystem>
#include <string>

using namespace drogon::orm;

DROGON_TEST(Sqlite3ParameterSafety)
{
    const auto dbPath =
        std::filesystem::current_path() / "orm_parameter_safety.db";
    std::filesystem::remove(dbPath);
    {
        auto client =
            DbClient::newSqlite3Client("filename=" + dbPath.string(), 1);
        client->execSqlSync("create table t(v text)");

        // Embedded NUL is stored, not truncated.
        client->execSqlSync("insert into t values(?)",
                            std::string("ab\0cd", 5));
        auto r = client->execSqlSync("select length(cast(v as blob)) from t");
        CHECK(r[0][0].as<int>() == 5);

        // Fewer arguments than placeholders on a cached statement is refused
        // rather than reusing the previous query's bindings.
        client->execSqlSync("select ?, ?", 1, std::string("x"));
        CHECK_THROWS_AS(client->execSqlSync("select ?, ?", 1), SqlError);
    }
    std::filesystem::remove(dbPath);
}
