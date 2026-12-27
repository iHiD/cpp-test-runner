// Sends a program's errors to the caller as error_raised and error_frame_added events,
// on the pipe named by INTEROP_CALLS.
//
// program_errors compile <program-dir> <compiler-output-file>
//   Sends one event for each error in the SARIF files that g++ wrote in the folder.
// program_errors crash <program-dir> <crash-report-file>
//   Sends the signal or exception that stopped the program, and the places in main.cpp that were running.

#include <boost/json.hpp>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <csignal>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <regex>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

namespace fs = std::filesystem;
namespace json = boost::json;

namespace {

const std::string entry_file = "main.cpp";

using Event = std::vector<std::string>;

std::string escape(const std::string &field)
{
    std::string escaped;
    for (char c : field) {
        switch (c) {
        case '\\': escaped += "\\\\"; break;
        case '\t': escaped += "\\t"; break;
        case '\n': escaped += "\\n"; break;
        case '\r': escaped += "\\r"; break;
        default: escaped += c;
        }
    }
    return escaped;
}

std::string unescape_report(const std::string &line)
{
    std::string text;
    for (size_t i = 0; i < line.size(); i++) {
        if (line[i] == '\\' && i + 1 < line.size()) {
            text += line[i + 1] == 'n' ? '\n' : line[i + 1];
            i++;
        } else {
            text += line[i];
        }
    }
    return text;
}

void send(const std::vector<Event> &events)
{
    const char *calls = std::getenv("INTEROP_CALLS");
    if (!calls || events.empty())
        return;
    std::ofstream pipe(calls);
    for (const Event &event : events) {
        for (size_t i = 0; i < event.size(); i++)
            pipe << (i ? "\t" : "") << escape(event[i]);
        pipe << "\n";
    }
}

std::string read_file(const std::string &path)
{
    std::ifstream file(path);
    std::stringstream content;
    content << file.rdbuf();
    return content.str();
}

std::string trim(const std::string &text)
{
    size_t start = text.find_first_not_of(" \n\t");
    size_t end = text.find_last_not_of(" \n\t");
    return start == std::string::npos ? "" : text.substr(start, end - start + 1);
}

struct Pair {
    std::string name;
    std::string value;
};

Event error_raised(const std::string &kind, int line, const std::string &type, const std::string &message,
                   const std::vector<Pair> &pairs)
{
    Event event{"@error_raised", kind, line > 0 ? std::to_string(line) : "", type, message};
    for (const Pair &pair : pairs) {
        if (!pair.value.empty()) {
            event.push_back(pair.name);
            event.push_back(pair.value);
        }
    }
    return event;
}

using Place = std::tuple<std::string, int, int>;

// Each error in the compiler's text output, keyed by its file, line and column.
// An error's text runs until the next error or warning, and includes its notes.
std::map<Place, std::string> diagnostic_texts(const std::string &output)
{
    static const std::regex header(R"(^([^\s:]+):(\d+):(\d+): (error|fatal error|warning|note): .*)");
    static const std::regex context(R"(^[^\s:]+: (In (static )?(member )?function|In instantiation|At global scope|In file included).*)");
    std::map<Place, std::string> texts;
    std::string *current = nullptr;
    std::istringstream lines(output);
    std::string line;
    while (std::getline(lines, line)) {
        std::smatch match;
        bool is_header = std::regex_match(line, match, header);
        if (std::regex_match(line, context) || (is_header && match[4] != "note"))
            current = nullptr;
        if (is_header && (match[4] == "error" || match[4] == "fatal error")) {
            Place place{fs::path(match[1].str()).filename().string(), std::stoi(match[2]), std::stoi(match[3])};
            auto [entry, added] = texts.emplace(place, "");
            current = added ? &entry->second : nullptr;
        }
        if (current)
            *current += (current->empty() ? "" : "\n") + line;
    }
    return texts;
}

std::vector<Event> compile_errors(const std::string &program_dir, const std::string &output)
{
    std::map<Place, std::string> texts = diagnostic_texts(output);
    std::vector<fs::path> reports;
    for (const auto &entry : fs::directory_iterator(program_dir))
        if (entry.path().extension() == ".sarif")
            reports.push_back(entry.path());
    std::sort(reports.begin(), reports.end());

    std::vector<Event> events;
    for (const fs::path &report : reports) {
        json::value sarif = json::parse(read_file(report.string()));
        for (const json::value &run : sarif.at("runs").as_array()) {
            const json::object &run_object = run.as_object();
            if (!run_object.contains("results"))
                continue;
            for (const json::value &result_value : run_object.at("results").as_array()) {
                const json::object &result = result_value.as_object();
                if (!result.contains("level") || result.at("level") != "error")
                    continue;
                std::string message = result.contains("message") ? json::value_to<std::string>(result.at("message").at("text")) : "";
                std::string file;
                int line = 0, column = 0, end_line = 0, end_column = 0;
                if (result.contains("locations") && !result.at("locations").as_array().empty()) {
                    const json::object &location = result.at("locations").as_array()[0].at("physicalLocation").as_object();
                    file = fs::path(json::value_to<std::string>(location.at("artifactLocation").at("uri"))).filename().string();
                    if (location.contains("region")) {
                        const json::object &region = location.at("region").as_object();
                        auto number = [&](const char *name) {
                            return region.contains(name) ? static_cast<int>(region.at(name).to_number<int64_t>()) : 0;
                        };
                        line = number("startLine");
                        column = number("startColumn");
                        end_column = number("endColumn");
                        end_line = region.contains("endLine") ? number("endLine") : line;
                    }
                }
                auto text = texts.find(Place{file, line, column});
                events.push_back(error_raised("compile", line, "", message, {
                    {"file", file},
                    {"start_column", column > 0 ? std::to_string(column) : ""},
                    {"end_line", end_column > 0 ? std::to_string(end_line) : ""},
                    {"end_column", end_column > 1 ? std::to_string(end_column - 1) : ""},
                    {"raw", text == texts.end() ? "" : text->second},
                }));
            }
        }
    }
    // A failed link, or a compiler that stopped before it wrote its report, names no error of its own.
    if (events.empty())
        events.push_back(error_raised("compile", 0, "", trim(output), {{"raw", trim(output)}}));
    return events;
}

std::string signal_name(int signal_number)
{
    switch (signal_number) {
    case SIGSEGV: return "SIGSEGV";
    case SIGBUS: return "SIGBUS";
    case SIGFPE: return "SIGFPE";
    case SIGILL: return "SIGILL";
    case SIGABRT: return "SIGABRT";
    default: return "signal " + std::to_string(signal_number);
    }
}

struct Frame {
    int line;
    std::string function;
};

std::vector<Frame> entry_frames(const std::string &program_dir, const std::vector<std::string> &addresses)
{
    std::vector<Frame> frames;
    if (addresses.empty())
        return frames;
    std::string command = "addr2line --functions --demangle --exe '" + program_dir + "/program'";
    for (const std::string &address : addresses)
        command += " " + address;
    FILE *output = popen(command.c_str(), "r");
    if (!output)
        return frames;
    std::vector<std::string> lines;
    char buffer[4096];
    while (fgets(buffer, sizeof buffer, output)) {
        std::string line = buffer;
        if (!line.empty() && line.back() == '\n')
            line.pop_back();
        lines.push_back(line);
    }
    pclose(output);

    for (size_t i = 0; i + 1 < lines.size(); i += 2) {
        const std::string &function = lines[i];
        const std::string &place = lines[i + 1];
        size_t colon = place.rfind(':');
        if (colon == std::string::npos || fs::path(place.substr(0, colon)).filename() != entry_file)
            continue;
        int line = std::atoi(place.c_str() + colon + 1);
        if (line > 0)
            frames.push_back({line, function.substr(0, function.find('('))});
    }
    return frames;
}

std::vector<Event> crash_error(const std::string &program_dir, const std::string &report)
{
    std::istringstream lines(report);
    std::string signal_line, type, message;
    if (!std::getline(lines, signal_line) || !std::getline(lines, type) || !std::getline(lines, message))
        return {};
    int signal_number = static_cast<int>(std::strtol(signal_line.c_str(), nullptr, 16));
    std::vector<std::string> addresses;
    for (std::string address; std::getline(lines, address);)
        if (!address.empty())
            addresses.push_back(address);

    // A program that dies of an exception nobody caught aborts, so its error is the exception.
    if (type.empty()) {
        type = signal_name(signal_number);
        message = strsignal(signal_number);
    } else {
        type = unescape_report(type);
        message = unescape_report(message);
    }

    std::vector<Frame> frames = entry_frames(program_dir, addresses);
    int line = frames.empty() ? 0 : frames[0].line;
    std::vector<Event> events{error_raised("runtime", line, type, message, {{"file", frames.empty() ? "" : entry_file}})};
    for (const Frame &frame : frames)
        events.push_back({"@error_frame_added", std::to_string(frame.line), entry_file, frame.function});
    return events;
}

}

int main(int argc, char *argv[])
{
    if (argc < 4) {
        std::cerr << "usage: program_errors compile|crash <program-dir> <file>\n";
        return 1;
    }
    std::string mode = argv[1];
    std::string content = read_file(argv[3]);
    try {
        send(mode == "compile" ? compile_errors(argv[2], content) : crash_error(argv[2], content));
    } catch (const std::exception &exception) {
        std::cerr << "program_errors: " << exception.what() << "\n";
        return 1;
    }
    return 0;
}
