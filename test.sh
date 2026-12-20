#!/usr/bin/env bash

echo "Arguments:" "$@"

os='linux'
run_tests=0
for arg in "$@"; do
    case "$arg" in
        -w)
            os='windows'
            ;;
        -t)
            run_tests=1
            ;;
        *)
            echo "Unknown argument: $arg" >&2
            echo "Usage: $0 [-w] [-t]" >&2
            exit 1
            ;;
    esac
done
echo "OS:" $os

src_dir=$(pwd)
test_root=build/lib/tests
if [ "X$os" = "Xwindows" ]; then
    test_root=$test_root/Debug
fi

if [ "X$os" = "Xlinux" ]; then
    drogon_ctl_exec=$(pwd)/build/drogon_ctl/drogon_ctl
else
    drogon_ctl_exec=$(pwd)/build/drogon_ctl/Debug/drogon_ctl.exe
    export PATH=$PATH:$src_dir/install/bin
fi
echo "drogon_ctl_exec: " ${drogon_ctl_exec}

if [ "X$os" = "Xwindows" ]; then
    integration_test_client_exec=./integration_test_client.exe
    integration_test_server_exec=./integration_test_server.exe
else
    integration_test_client_exec=./integration_test_client
    integration_test_server_exec=./integration_test_server
fi

function update_config_line()
{
    local key="$1"
    local value="$2"
    local file="$3"
    sed -i.bak -e "s/\"${key}\".*$/\"${key}\": ${value},/" "$file"
    rm -f "$file.bak"
}

function cleanup_integration_test_server()
{
    if [ "X$os" = "Xwindows" ]; then
        taskkill //F //IM integration_test_server.exe > /dev/null 2>&1 || true
    else
        killall integration_test_server > /dev/null 2>&1 || true
        pkill -f '/integration_test_server$' > /dev/null 2>&1 || true
    fi
}

function wait_for_url()
{
    local url="$1"
    local timeout_seconds="$2"
    local curl_args=(--silent --show-error --output /dev/null --max-time 2)

    if [ "$url" != "${url#https://}" ]; then
        curl_args+=(--insecure)
    fi

    local attempt=0
    while [ $attempt -lt $timeout_seconds ]; do
        if curl "${curl_args[@]}" "$url"; then
            return 0
        fi

        attempt=$((attempt + 1))
        sleep 1
    done

    return 1
}

function wait_for_integration_test_server()
{
    local server_pid="$1"
    local server_log="$2"

    if ! wait_for_url "http://127.0.0.1:8848/" 30; then
        echo "Timed out waiting for integration_test_server to accept HTTP requests"
        if kill -0 "$server_pid" > /dev/null 2>&1; then
            echo "integration_test_server is still running, recent log output:"
        else
            echo "integration_test_server exited before becoming ready, recent log output:"
        fi
        if [ -f "$server_log" ]; then
            tail -n 50 "$server_log"
        fi
        return 1
    fi

    wait_for_url "https://127.0.0.1:8849/" 5 > /dev/null 2>&1 || true
    return 0
}

function get_cpu_count()
{
    if command -v nproc > /dev/null 2>&1; then
        nproc
        return
    fi

    if command -v getconf > /dev/null 2>&1; then
        getconf _NPROCESSORS_ONLN
        return
    fi

    if command -v sysctl > /dev/null 2>&1; then
        sysctl -n hw.logicalcpu
        return
    fi

    echo 1
}

trap cleanup_integration_test_server EXIT

# Run the integration test server in the background and wait until it is ready.
function do_integration_test()
{
    pushd "$test_root"
    update_config_line "run_as_daemon" "false" config.example.json
    update_config_line "relaunch_on_error" "false" config.example.json
    update_config_line "number_of_threads" "1" config.example.json
    update_config_line "use_brotli" "true" config.example.json
    update_config_line "use_zstd" "true" config.example.json

    if [ "$1" = "stream_mode" ]; then
        update_config_line "enable_request_stream" "true" config.example.json
    else
        update_config_line "enable_request_stream" "false" config.example.json
    fi

    if [ ! -f "$integration_test_client_exec" ]; then
        echo "Build failed"
        exit -1
    fi
    if [ ! -f "$integration_test_server_exec" ]; then
        echo "Build failed"
        exit -1
    fi

    cleanup_integration_test_server

    local server_log=integration_test_server.log
    rm -f "$server_log"
    "$integration_test_server_exec" > "$server_log" 2>&1 &
    local server_pid=$!

    if ! wait_for_integration_test_server "$server_pid" "$server_log"; then
        exit -1
    fi

    echo "Running the integration test $1"
    "$integration_test_client_exec" -s

    if [ $? -ne 0 ]; then
        echo "Integration test failed $1"
        if [ -f "$server_log" ]; then
            tail -n 50 "$server_log"
        fi
        exit -1
    fi

    cleanup_integration_test_server
    popd
}

#Test drogon_ctl
function do_drogon_ctl_test()
{
    echo "Testing drogon_ctl"
    pushd "$test_root"
    rm -rf drogon_test

    ${drogon_ctl_exec} create project drogon_test

    ls -la
    cd drogon_test/controllers

    ${drogon_ctl_exec} create controller Test::SimpleCtrl
    ${drogon_ctl_exec} create controller -h Test::HttpCtrl
    ${drogon_ctl_exec} create controller -w Test::WebsockCtrl
    ${drogon_ctl_exec} create controller SimpleCtrl
    ${drogon_ctl_exec} create controller -h HttpCtrl
    ${drogon_ctl_exec} create controller -w WebsockCtrl

    if [ ! -f "Test_SimpleCtrl.h" -o ! -f "Test_SimpleCtrl.cc" -o ! -f "Test_HttpCtrl.h" -o ! -f "Test_HttpCtrl.cc" -o ! -f "Test_WebsockCtrl.h" -o ! -f "Test_WebsockCtrl.cc" ]; then
        echo "Failed to create controllers"
        exit -1
    fi

    if [ ! -f "SimpleCtrl.h" -o ! -f "SimpleCtrl.cc" -o ! -f "HttpCtrl.h" -o ! -f "HttpCtrl.cc" -o ! -f "WebsockCtrl.h" -o ! -f "WebsockCtrl.cc" ]; then
        echo "Failed to create controllers"
        exit -1
    fi

    cd ../filters

    ${drogon_ctl_exec} create filter Test::TestFilter

    if [ ! -f "Test_TestFilter.h" -o ! -f "Test_TestFilter.cc" ]; then
        echo "Failed to create filters"
        exit -1
    fi

    cd ../plugins

    ${drogon_ctl_exec} create plugin Test::TestPlugin

    if [ ! -f "Test_TestPlugin.h" -o ! -f "Test_TestPlugin.cc" ]; then
        echo "Failed to create plugins"
        exit -1
    fi

    # Test namespace customization feature for model generation
    cd ..
    mkdir -p test_models
    cd test_models

    if command -v sqlite3 > /dev/null 2>&1; then
        echo "Testing namespace customization feature..."
        sqlite3 test.db "CREATE TABLE users (id INTEGER PRIMARY KEY AUTOINCREMENT, username TEXT NOT NULL, email TEXT NOT NULL);"

        run_ns_test() {
            local ns_config="$1"
            local ns_cli="$2"
            local expected_ns="$3"
            local description="$4"
            local expect_empty="$5"

            cat > model.json <<EOF
{
    "rdbms": "sqlite3",
    "filename": "test.db",
    "namespace": "$ns_config",
    "tables": [],
    "restful_api_controllers": {"enabled": false}
}
EOF

            if [ "$ns_cli" != "SKIP" ]; then
                ${drogon_ctl_exec} create model . --table=users --namespace "$ns_cli" -f > /dev/null 2>&1
            else
                ${drogon_ctl_exec} create model . --table=users -f > /dev/null 2>&1
            fi

            if [ ! -f "Users.h" ] || [ ! -f "Users.cc" ]; then
                echo "✗ Failed to create model files: $description"
                exit -1
            fi

            if [ "$expect_empty" = "true" ]; then
                if ! grep -q "namespace drogon_model" Users.h || grep -q "namespace drogon_model::" Users.h; then
                    echo "✗ Empty namespace test failed: $description"
                    exit -1
                fi
            else
                if ! grep -q "namespace $expected_ns" Users.h || ! grep -q "using namespace drogon_model::$expected_ns" Users.cc; then
                    echo "✗ Namespace test failed: $description"
                    exit -1
                fi
            fi
            echo "✓ $description"
            rm -f Users.h Users.cc
        }

        run_ns_test "myapp" "SKIP" "myapp" "Custom namespace from config"
        run_ns_test "" "cli_ns" "cli_ns" "Custom namespace from CLI option"
        run_ns_test "config_ns" "override_ns" "override_ns" "CLI namespace overrides config"
        run_ns_test "should_be_ignored" "" "" "Empty namespace from CLI" "true"

        echo "Testing auto-detected relationship names..."
        sqlite3 test.db "CREATE TABLE types (id INTEGER PRIMARY KEY, name TEXT); CREATE TABLE cars (id INTEGER PRIMARY KEY, plate_type_id INTEGER REFERENCES types(id), color_id INTEGER REFERENCES types(id));"
        ${drogon_ctl_exec} create model . --table=cars -f > /dev/null 2>&1
        if ! grep -q "Types getPlateType(" Cars.h ||
            ! grep -q "Types getColor(" Cars.h ||
            grep -q "Types getTypes(" Cars.h; then
            echo "✗ Auto-detected relationship name test failed"
            exit -1
        fi
        echo "✓ Auto-detected relationship names are unique"

        cd ..
        rm -rf test_models
        echo "Namespace customization tests passed"
    else
        echo "sqlite3 not found, skipping namespace customization tests"
        cd ..
        rm -rf test_models
    fi

    cd views

    echo "Hello, world!" >>hello.csp

    cd ../build

    make_flags=''
    cmake_gen=''
    parallel=1
    cpu_count=$(get_cpu_count)

    # simulate ninja's parallelism
    case $cpu_count in
    1)
        parallel=$((cpu_count + 1))
        ;;
    2)
        parallel=$((cpu_count + 1))
        ;;
    *)
        parallel=$((cpu_count + 2))
        ;;
    esac

    if [ "X$os" = "Xlinux" ]; then
        if command -v ninja > /dev/null 2>&1; then
            cmake_gen='-G Ninja'
        else
            make_flags="$make_flags -j$parallel"
        fi
    else
        cmake_gen="$cmake_gen -DCMAKE_TOOLCHAIN_FILE=$src_dir/conan_toolchain.cmake \
                              -DCMAKE_PREFIX_PATH=$src_dir/install \
                              -DCMAKE_POLICY_DEFAULT_CMP0091=NEW \
                              -DCMAKE_CXX_STANDARD=17"
    fi
    cmake .. $cmake_gen

    if [ $? -ne 0 ]; then
        echo "Failed to run CMake for example project"
        exit -1
    fi

    cmake --build . -- $make_flags

    if [ $? -ne 0 ]; then
        echo "Error in testing"
        exit -1
    fi

        if [ "X$os" = "Xlinux" ]; then
            if [ ! -f "drogon_test" ]; then
                    echo "Failed to build drogon_test"
                    exit -1
            fi
    else
      if [ ! -f "Debug\drogon_test.exe" ]; then
          echo "Failed to build drogon_test"
          exit -1
      fi
    fi

    cd ../../
    rm -rf drogon_test
    popd
}

#unit testing
function do_unittest()
{
    echo "Unit testing"
    pushd "$src_dir/build"

    local ctest_args=(. --output-on-failure)
    if [ "X$os" = "Xwindows" ]; then
        # The Visual Studio generator is multi-config, so the configuration
        # has to be passed explicitly.
        ctest_args+=(-C Debug)
        # Tests that are known to fail or hang on Windows. They are tracked
        # separately so that the rest of the suite still runs in CI.
        local excluded_tests='^(CookieSameSite|TcpClientRetry\.StopCancelsPendingRetry)$'
        echo "Excluding known Windows failures: $excluded_tests"
        ctest_args+=(-E "$excluded_tests")
        # Do not let a single hanging test consume the whole CI job.
        ctest_args+=(--timeout 120)
    fi

    ctest "${ctest_args[@]}"
    if [ $? -ne 0 ]; then
        echo "Error in unit testing"
        exit -1
    fi
    popd
}

function do_db_test()
{
    if [ "X$os" = "Xwindows" ]; then
        # These tests need live MySQL/PostgreSQL/Redis servers, which the
        # Windows CI image does not provide.
        echo "Skipping database tests on Windows"
        return
    fi

    pushd "$src_dir/build"
    if [ -f "./orm_lib/tests/db_test" ]; then
        echo "Test database"
        ./orm_lib/tests/db_test -s
        if [ $? -ne 0 ]; then
            echo "Error in testing"
            exit -1
        fi
    fi
    if [ -f "./orm_lib/tests/pipeline_test" ]; then
        echo "Test pipeline mode"
        ./orm_lib/tests/pipeline_test -s
        if [ $? -ne 0 ]; then
            echo "Error in testing"
            exit -1
        fi
    fi
    if [ -f "./orm_lib/tests/db_listener_test" ]; then
        echo "Test DbListener"
        ./orm_lib/tests/db_listener_test -s
        if [ $? -ne 0 ]; then
            echo "Error in testing"
            exit -1
        fi
    fi
    if [ -f "./orm_lib/tests/conn_options_test" ]; then
        echo "Test connection options"
        ./orm_lib/tests/conn_options_test -s
        if [ $? -ne 0 ]; then
            echo "Error in testing"
            exit -1
        fi
    fi
    if [ -f "./orm_lib/tests/db_api_test" ]; then
        echo "Test getDbClient() api"
        ./orm_lib/tests/db_api_test -s
        if [ $? -ne 0 ]; then
            echo "Error in testing"
            exit -1
        fi
    fi
    if [ -f "./orm_lib/tests/transaction_connection_leak_test" ]; then
        echo "Test transaction connection lifecycle"
        ./orm_lib/tests/transaction_connection_leak_test -s
        if [ $? -ne 0 ]; then
            echo "Error in testing"
            exit -1
        fi
    fi
    if [ -f "./nosql_lib/redis/tests/redis_test" ]; then
        echo "Test redis"
        ./nosql_lib/redis/tests/redis_test -s
        if [ $? -ne 0 ]; then
            echo "Error in testing"
            exit -1
        fi
    fi
}

if [ ! -f "$drogon_ctl_exec" ]
then
    echo "Warning: No built drogon_ctl, skip integration test and drogon_ctl test"
else
    do_integration_test
    do_integration_test stream_mode
    do_drogon_ctl_test
fi

if [ "$run_tests" = "1" ]; then
    do_unittest
    do_db_test
fi

echo "Everything is ok!"
exit 0
