#include <drogon/drogon_test.h>
#include <drogon/orm/DbClient.h>
#include <drogon/orm/Exception.h>
#include <string>

using namespace drogon::orm;

DROGON_TEST(PostgresRejectsNulInTextParameter)
{
    // The check runs before the query reaches the connection, so no server
    // is needed.
    auto client = DbClient::newPgClient(
        "host=127.0.0.1 port=1 dbname=none user=none connect_timeout=1", 1);
    CHECK_THROWS_AS(client->execSqlSync("select $1",
                                        std::string("admin\0x", 7)),
                    SqlError);
}
