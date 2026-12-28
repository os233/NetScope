#include "TestHarness.hpp"
#include "MockServer.hpp"
#include "Json.hpp"
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace netscope;

namespace {

// Launch CLI directly (no cmd.exe quoting layer) and capture stdout+stderr plus exit code.
int run_cli(const std::string& command_line, std::string& output) {
    int wlen = MultiByteToWideChar(CP_UTF8, 0, command_line.data(),
        static_cast<int>(command_line.size()), nullptr, 0);
    std::wstring wide(static_cast<std::size_t>(wlen), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, command_line.data(),
        static_cast<int>(command_line.size()), wide.data(), wlen);

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE read_h = nullptr, write_h = nullptr;
    if (!CreatePipe(&read_h, &write_h, &sa, 0)) return -1;
    SetHandleInformation(read_h, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = write_h;
    si.hStdError = write_h;
    PROCESS_INFORMATION pi{};
    BOOL ok = CreateProcessW(nullptr, wide.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(write_h);
    if (!ok) {
        CloseHandle(read_h);
        return -1;
    }
    char buf[1024];
    DWORD got = 0;
    while (ReadFile(read_h, buf, sizeof(buf), &got, nullptr) && got > 0) {
        output.append(buf, got);
    }
    CloseHandle(read_h);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return static_cast<int>(code);
}

std::string quote(const std::string& s) {
    return "\"" + s + "\"";
}

} // namespace

NS_TEST(cli, probe_offline_json_and_exports) {
    mock::HttpMock server(0, 200, 0);
    auto dir = std::filesystem::temp_directory_path() / "netscope_cli_e2e";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    auto csv = (dir / "out.csv").string();
    auto json = (dir / "out.json").string();

    std::string cmd = quote(NETSCOPE_CLI_PATH) + " probe "
        "--target 127.0.0.1:" + std::to_string(server.port()) +
        " --url http://127.0.0.1:" + std::to_string(server.port()) + "/health"
        " --samples 2 --timeout 600 --json --no-history"
        " --export-csv " + quote(csv) + " --export-json " + quote(json);
    std::string output;
    int rc = run_cli(cmd, output);
    if (rc != 0) std::cerr << "CLI output: " << output << "\n";
    CHECK_EQ(rc, 0);
    CHECK(output.find("\"http_status\": 200") != std::string::npos ||
          output.find("\"http_status\":200") != std::string::npos);
    CHECK(output.find("\"direct\"") != std::string::npos);
    CHECK(std::filesystem::exists(csv));
    CHECK(std::filesystem::exists(json));
    // Export completeness: full result fields must be present, not just file existence.
    {
        std::ifstream in(json, std::ios::binary);
        std::stringstream ss; ss << in.rdbuf();
        auto parsed = storage::Json::parse(ss.str());
        CHECK(parsed.has_value());
        const auto& root = parsed->as_object();
        CHECK_EQ(root.at("count").as_number(), 1.0); // one ProbeResult per job; --samples 2 = 2 ICMP echoes
        const auto& arr = root.at("results").as_array();
        CHECK_EQ(arr.size(), 1u);
        CHECK_EQ(arr[0].as_object().at("path").as_string(), "direct");
        CHECK(arr[0].as_object().at("actual_path").as_string().find("direct") != std::string::npos);
        CHECK_EQ(arr[0].as_object().at("http_status").as_number(), 200.0);
        CHECK(arr[0].as_object().at("success").as_bool());
        CHECK(arr[0].as_object().at("stages").as_array().size() >= 2u);
    }
    {
        std::ifstream in(csv, std::ios::binary);
        std::stringstream ss; ss << in.rdbuf();
        const std::string text = ss.str();
        CHECK(text.find("actual_path,success,error_code") != std::string::npos);
        CHECK(text.find("direct [WinHTTP NO_PROXY") != std::string::npos);
        CHECK(text.find(",200,") != std::string::npos);
    }
    std::filesystem::remove_all(dir);
    return 0;
}

NS_TEST(cli, refuses_public_target_without_optin) {
    std::string cmd = quote(NETSCOPE_CLI_PATH) + " probe --target github.com:443 --no-history";
    std::string output;
    int rc = run_cli(cmd, output);
    CHECK_EQ(rc, 2);
    CHECK(output.find("--allow-public-net") != std::string::npos);
    return 0;
}

NS_TEST(cli, refuses_public_proxy_endpoint_without_optin) {
    // No connection is made: rejection happens in shared validation before engine.run.
    std::string http_cmd = quote(NETSCOPE_CLI_PATH) +
        " probe --target 127.0.0.1:8080 --http-proxy 8.8.8.8:8080 --no-history --timeout 200";
    std::string http_out;
    CHECK_EQ(run_cli(http_cmd, http_out), 2);
    CHECK(http_out.find("HTTP 代理") != std::string::npos);
    CHECK(http_out.find("--allow-public-net") != std::string::npos);

    std::string socks_cmd = quote(NETSCOPE_CLI_PATH) +
        " probe --target 127.0.0.1:8080 --socks5-proxy 1.1.1.1:1080 --no-history --timeout 200";
    std::string socks_out;
    CHECK_EQ(run_cli(socks_cmd, socks_out), 2);
    CHECK(socks_out.find("SOCKS5 代理") != std::string::npos);
    CHECK(socks_out.find("--allow-public-net") != std::string::npos);

    std::string lookalike_cmd = quote(NETSCOPE_CLI_PATH) +
        " probe --target 127.evil.com:443 --no-history --timeout 200";
    std::string lookalike_out;
    CHECK_EQ(run_cli(lookalike_cmd, lookalike_out), 2);
    return 0;
}
