// summit-cli (#738): drives the running Summit from scripts, over its MCP
// server on this computer (docs/mcp.md). The commands are in
// src/core/CommandLine; this is the profile, the connection and the output.
#include "core/CommandLine.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <thread>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <shlobj.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#ifdef __HAIKU__
#include <FindDirectory.h>
#endif

#ifndef SUMMIT_VERSION
#define SUMMIT_VERSION "0.1.0"
#endif

using namespace summit::cli;
namespace fs = std::filesystem;

namespace {

struct Failure {
    int status;
    std::string text;
};

#ifdef _WIN32
using Socket = SOCKET;
constexpr Socket kNoSocket = INVALID_SOCKET;
void Close(Socket socket) { closesocket(socket); }
#else
using Socket = int;
constexpr Socket kNoSocket = -1;
void Close(Socket socket) { close(socket); }
#endif

// Arguments are UTF-8 on every system.
fs::path PathOf(const std::string& text) { return fs::path(std::u8string(text.begin(), text.end())); }
std::string TextOf(const fs::path& path)
{
    const auto text = path.u8string();
    return std::string(text.begin(), text.end());
}

fs::path DefaultProfile()
{
#ifdef _WIN32
    PWSTR local = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) return {};
    const fs::path path = fs::path(local) / L"Summit";
    CoTaskMemFree(local);
    return path;
#elif defined(__HAIKU__)
    char settings[B_PATH_NAME_LENGTH];
    if (find_directory(B_USER_SETTINGS_DIRECTORY, -1, false, settings, sizeof(settings)) != B_OK) return {};
    return fs::path(settings) / "SummitModern";
#else
    if (const char* config = std::getenv("XDG_CONFIG_HOME"); config && *config == '/') return fs::path(config) / "summit";
    const char* home = std::getenv("HOME");
    return home ? fs::path(home) / ".config" / "summit" : fs::path();
#endif
}

// The server's port and token, from the profile only its owner can read.
void ReadServer(const Command& command, int& port, std::string& token)
{
    const auto folder = command.profile.empty() ? DefaultProfile() : PathOf(command.profile);
    Json data;
    for (int tries = 0;; ++tries) {
        std::ifstream file(folder / "profile.json", std::ios::binary);
        if (file) data = Json::parse(file, nullptr, false);
#ifdef _WIN32
        // Windows refuses to open the file for a moment while Summit saves it.
        if (!data.is_object() && tries < 20) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }
#endif
        break;
    }
    if (!data.is_object()) throw Failure { kUnreachable, "No Summit profile in " + TextOf(folder) + "." };
    const auto mcp = data.value("mcp", Json::object());
    if (!mcp.is_object() || !mcp.contains("enabled") || mcp["enabled"] != true || !mcp.contains("token") || !mcp["token"].is_string())
        throw Failure { kUnreachable, "Summit's debugging server is off. Turn it on in Preferences > Developer (Let debugging tools connect to Summit)." };
    token = mcp["token"].get<std::string>();
    if (token.empty() || token.find_first_of("\r\n") != std::string::npos) throw Failure { kUnreachable, "The profile's access token is not usable." };
    port = mcp.contains("port") && mcp["port"].is_number_integer() ? mcp["port"].get<int>() : 7790;
}

class Connection {
public:
    Connection(int port, std::string token) : fPort(port), fToken(std::move(token)) {}
    ~Connection()
    {
        try {
            int status = 0;
            if (!fSession.empty()) Send("DELETE", "", status);
        } catch (const Failure&) {
        }
    }
    void Start()
    {
        const Json request = { { "protocolVersion", "2025-06-18" }, { "capabilities", Json::object() }, { "clientInfo", { { "name", "summit-cli" }, { "version", SUMMIT_VERSION } } } };
        Ask("initialize", request);
        int status = 0;
        Send("POST", Json({ { "jsonrpc", "2.0" }, { "method", "notifications/initialized" } }).dump(), status);
    }
    Json Ask(const char* method, const Json& parameters)
    {
        int status = 0;
        const auto body = Send("POST", Json({ { "jsonrpc", "2.0" }, { "id", ++fID }, { "method", method }, { "params", parameters } }).dump(-1, ' ', false, Json::error_handler_t::replace), status);
        if (status == 401) throw Failure { kRefused, "Summit refused the access token." };
        if (status == 403) throw Failure { kRefused, "Summit was not allowed to answer this command." };
        const auto reply = Json::parse(body, nullptr, false);
        if (status != 200 || !reply.is_object()) throw Failure { kFailed, "Summit's server answered with status " + std::to_string(status) + "." };
        if (const auto error = reply.find("error"); error != reply.end()) throw Failure { kFailed, error->is_object() ? error->value("message", "The request failed.") : "The request failed." };
        return reply.value("result", Json::object());
    }
    Json Call(const std::string& tool, const Json& arguments)
    {
        auto result = Ask("tools/call", { { "name", tool }, { "arguments", arguments } });
        if (result.value("isError", false)) {
            const auto data = AnswerData(result);
            throw Failure { kFailed, data.is_string() ? data.get<std::string>() : data.dump() };
        }
        return result;
    }

private:
    std::string Send(const char* method, const std::string& body, int& status)
    {
        const Socket connection = socket(AF_INET, SOCK_STREAM, 0);
        if (connection == kNoSocket) throw Failure { kUnreachable, "No connection could be made." };
        struct Closer {
            Socket socket;
            ~Closer() { Close(socket); }
        } closer { connection };
        sockaddr_in address {};
        address.sin_family = AF_INET;
        address.sin_port = htons(static_cast<uint16_t>(fPort));
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (connect(connection, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0)
            throw Failure { kUnreachable, "Summit is not running, or its debugging server is not listening on port " + std::to_string(fPort) + "." };
        std::string request = std::string(method) + " /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\nAccept: application/json\r\nAuthorization: Bearer " + fToken
            + "\r\n" + (fSession.empty() ? "" : "Mcp-Session-Id: " + fSession + "\r\n") + (body.empty() ? "" : "Content-Type: application/json\r\n")
            + "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
        for (size_t sent = 0; sent < request.size();) {
            const auto count = send(connection, request.data() + sent, static_cast<int>(std::min<size_t>(request.size() - sent, 1 << 20)), 0);
            if (count <= 0) throw Failure { kUnreachable, "Summit closed the connection." };
            sent += size_t(count);
        }
        std::string answer;
        char buffer[65536];
        while (true) {
            const auto count = recv(connection, buffer, sizeof(buffer), 0);
            if (count <= 0) break;
            answer.append(buffer, size_t(count));
        }
        const size_t end = answer.find("\r\n\r\n");
        if (end == std::string::npos || answer.size() < 12 || !answer.starts_with("HTTP/1.")) throw Failure { kUnreachable, "Port " + std::to_string(fPort) + " did not answer as Summit does." };
        status = std::atoi(answer.c_str() + 9);
        std::istringstream headers(answer.substr(0, end));
        for (std::string line; std::getline(headers, line);) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            std::string name = line.substr(0, line.find(':'));
            for (auto& c : name) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
            if (name != "mcp-session-id") continue;
            auto value = line.substr(name.size() + 1);
            value.erase(0, value.find_first_not_of(' '));
            if (!value.empty() && value.size() <= 128) fSession = value;
        }
        return answer.substr(end + 4);
    }
    int fPort;
    std::string fToken, fSession;
    int fID = 0;
};

std::string Decode64(const std::string& text)
{
    std::string out;
    uint32_t bits = 0;
    int count = 0;
    for (char c : text) {
        const int value = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (value < 0) continue;
        bits = (bits << 6) | uint32_t(value);
        if ((count += 6) >= 8) out += static_cast<char>((bits >> (count -= 8)) & 0xFF);
    }
    return out;
}

int Wait(Connection& connection, Command& command, const Json& tools)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(command.timeout);
    Command check;
    check.kind = Command::Kind::Call;
    check.verb = "eval";
    check.tool = "evaluate";
    check.arguments = { { "script", "!!(" + command.script + ")" } };
    if (!command.tab.empty()) check.arguments["tab"] = command.tab;
    if (!command.script.empty())
        if (const auto problem = Adapt(check, tools); !problem.empty()) throw Failure { kFailed, problem };
    while (true) {
        const auto reached = Reached(command, AnswerData(connection.Call("tabs", Json::object())));
        if (!reached) throw Failure { kFailed, command.tab.empty() ? "There is no tab." : "There is no tab " + command.tab + "." };
        if (*reached) {
            if (command.script.empty()) return kOk;
            // A page that is just being replaced answers with an error: ask again.
            try {
                const auto text = AnswerText(check, AnswerData(connection.Call(check.tool, check.arguments)));
                if (text == "true\n") return kOk;
            } catch (const Failure& failure) {
                if (failure.status != kFailed) throw;
            }
        }
        if (std::chrono::steady_clock::now() >= end) throw Failure { kTimeout, "The wait timed out." };
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
}

int Run(Command& command)
{
    if (command.kind == Command::Kind::Help) { std::cout << HelpText(); return kOk; }
    if (command.kind == Command::Kind::Version) { std::cout << "summit-cli " SUMMIT_VERSION "\n"; return kOk; }
    int port = 0;
    std::string token;
    ReadServer(command, port, token);
    Connection connection(port, token);
    connection.Start();
    const auto tools = connection.Ask("tools/list", Json::object()).value("tools", Json::array());
    switch (command.kind) {
    case Command::Kind::Tools:
        if (command.json) std::cout << tools.dump(2) << "\n";
        else for (const auto& tool : tools) std::cout << tool.value("name", "") << "\t" << tool.value("description", "") << "\n";
        return kOk;
    case Command::Kind::Wait: return Wait(connection, command, tools);
    case Command::Kind::Watch:
        for (Watcher watcher;; std::this_thread::sleep_for(std::chrono::duration<double>(command.interval))) {
            for (const auto& event : watcher.Update(AnswerData(connection.Call("tabs", Json::object())))) std::cout << event.dump(-1, ' ', false, Json::error_handler_t::replace) << "\n";
            std::cout.flush();
            if (!std::cout) return kOk; // the reader has gone
        }
    default: break;
    }
    if (const auto problem = Adapt(command, tools); !problem.empty()) throw Failure { kFailed, problem };
    const auto result = connection.Call(command.tool, command.arguments);
    if (!command.output.empty()) {
        std::string image;
        for (const auto& block : result.value("content", Json::array()))
            if (block.value("type", "") == "image") image = Decode64(block.value("data", ""));
        if (image.empty()) throw Failure { kFailed, "Summit gave no picture." };
        std::ofstream file(PathOf(command.output), std::ios::binary | std::ios::trunc);
        if (!file.write(image.data(), std::streamsize(image.size())) || !file.flush()) throw Failure { kFailed, "Could not write " + command.output + "." };
        return kOk;
    }
    const auto data = AnswerData(result);
    std::cout << (command.json ? data.dump(2, ' ', false, Json::error_handler_t::replace) + "\n" : AnswerText(command, data));
    return kOk;
}

} // namespace

static int Main(const std::vector<std::string>& arguments)
{
    std::string error;
    auto command = Parse(arguments, error);
    if (!command) {
        std::cerr << "summit-cli: " << error << "\n";
        return kUsage;
    }
    try {
        return Run(*command);
    } catch (const Failure& failure) {
        std::cerr << "summit-cli: " << failure.text << "\n";
        return failure.status;
    } catch (const std::exception& exception) {
        std::cerr << "summit-cli: " << exception.what() << "\n";
        return kFailed;
    }
}

#ifdef _WIN32
int wmain(int argc, wchar_t** argv)
{
    std::vector<std::string> arguments;
    for (int i = 1; i < argc; ++i) {
        const int length = WideCharToMultiByte(CP_UTF8, 0, argv[i], -1, nullptr, 0, nullptr, nullptr);
        std::string text(size_t(std::max(length, 1)), '\0');
        WideCharToMultiByte(CP_UTF8, 0, argv[i], -1, text.data(), length, nullptr, nullptr);
        text.pop_back();
        arguments.push_back(std::move(text));
    }
    WSADATA data;
    WSAStartup(MAKEWORD(2, 2), &data);
    // The code page is the console's, not the program's: it goes back.
    const UINT before = GetConsoleOutputCP();
    SetConsoleOutputCP(CP_UTF8);
    const int status = Main(arguments);
    std::cout.flush();
    if (before) SetConsoleOutputCP(before);
    return status;
}
#else
int main(int argc, char** argv)
{
    return Main({ argv + 1, argv + argc });
}
#endif
