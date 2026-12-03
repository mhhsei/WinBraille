#pragma once
#include <string>
#include <mutex>
#include <cstdio>

class Logger {
public:
    static Logger& Instance();

    void Init(const std::wstring& logDir);
    void SetEnabled(bool enabled);
    bool IsEnabled() const;

    void Log(const std::string& category, const std::string& message);
    void LogFormat(const std::string& category, const char* fmt, ...);

    std::wstring GetLogFilePath() const { return m_logPath; }

private:
    Logger();
    ~Logger();

    bool m_enabled;
    std::wstring m_logPath;
    std::mutex m_mutex;
    FILE* m_file;

    std::string GetCurrentTimestamp();
};
