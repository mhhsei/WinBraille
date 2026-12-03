#include "logger.h"
#include <windows.h>
#include <cstdarg>
#include <vector>
#include <chrono>
#include <iomanip>
#include <sstream>

Logger& Logger::Instance() {
    static Logger instance;
    return instance;
}

Logger::Logger() : m_enabled(false), m_file(nullptr) {}

Logger::~Logger() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_file) {
        fclose(m_file);
        m_file = nullptr;
    }
}

void Logger::Init(const std::wstring& logDir) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_logPath = logDir + L"\\BKey.log";
}

void Logger::SetEnabled(bool enabled) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_enabled = enabled;
    if (!m_enabled && m_file) {
        fclose(m_file);
        m_file = nullptr;
    }
}

bool Logger::IsEnabled() const {
    return m_enabled;
}

std::string Logger::GetCurrentTimestamp() {
    auto now = std::chrono::system_clock::now();
    auto in_time_t = std::chrono::system_clock::to_time_t(now);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;

    std::tm bt;
    localtime_s(&bt, &in_time_t);

    std::ostringstream ss;
    ss << std::put_time(&bt, "%Y-%m-%d %H:%M:%S") << '.' << std::setfill('0') << std::setw(3) << ms.count();
    return ss.str();
}

void Logger::Log(const std::string& category, const std::string& message) {
    if (!m_enabled) return;

    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_file) {
        m_file = _wfopen(m_logPath.c_str(), L"a");
        if (!m_file) return;
    }

    std::string line = "[" + GetCurrentTimestamp() + "] [" + category + "] " + message + "\n";
    fputs(line.c_str(), m_file);
    fflush(m_file);
}

void Logger::LogFormat(const std::string& category, const char* fmt, ...) {
    if (!m_enabled) return;

    va_list args;
    va_start(args, fmt);
    va_list argsCopy;
    va_copy(argsCopy, args);
    int len = vsnprintf(nullptr, 0, fmt, argsCopy);
    va_end(argsCopy);

    if (len <= 0) {
        va_end(args);
        return;
    }

    std::vector<char> buf(len + 1);
    vsnprintf(buf.data(), buf.size(), fmt, args);
    va_end(args);

    Log(category, std::string(buf.data()));
}
