#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>

#include <iostream>
#include <string>
#include <vector>

#pragma comment(lib, "winhttp.lib")

struct UrlParts
{
    std::wstring host;
    std::wstring pathAndQuery;
    INTERNET_PORT port = 0;
    bool secure = false;
};

bool ParseUrl(const std::wstring& url, UrlParts& out)
{
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);

    parts.dwHostNameLength = static_cast<DWORD>(-1);
    parts.dwUrlPathLength = static_cast<DWORD>(-1);
    parts.dwExtraInfoLength = static_cast<DWORD>(-1);

    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts))
        return false;

    out.host.assign(parts.lpszHostName, parts.dwHostNameLength);
    out.pathAndQuery.assign(parts.lpszUrlPath, parts.dwUrlPathLength);

    if (parts.dwExtraInfoLength > 0)
    {
        out.pathAndQuery.append(
            parts.lpszExtraInfo,
            parts.dwExtraInfoLength);
    }

    out.port = parts.nPort;
    out.secure = (parts.nScheme == INTERNET_SCHEME_HTTPS);
    return true;
}

bool HttpGet(const std::wstring& url, std::string& response)
{
    UrlParts parts;

    if (!ParseUrl(url, parts))
    {
        std::cerr << "URL parse failed: " << GetLastError() << "\n";
        return false;
    }

    HINTERNET session = WinHttpOpen(
        L"RoadRouter/1.0",
        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0);

    if (!session)
    {
        std::cerr << "WinHttpOpen failed: " << GetLastError() << "\n";
        return false;
    }

    WinHttpSetTimeouts(session, 5000, 5000, 10000, 15000);

    HINTERNET connection = WinHttpConnect(
        session,
        parts.host.c_str(),
        parts.port,
        0);

    if (!connection)
    {
        std::cerr << "WinHttpConnect failed: " << GetLastError() << "\n";
        WinHttpCloseHandle(session);
        return false;
    }

    DWORD flags = parts.secure ? WINHTTP_FLAG_SECURE : 0;

    HINTERNET request = WinHttpOpenRequest(
        connection,
        L"GET",
        parts.pathAndQuery.c_str(),
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        flags);

    if (!request)
    {
        std::cerr << "WinHttpOpenRequest failed: " << GetLastError() << "\n";
        WinHttpCloseHandle(connection);
        WinHttpCloseHandle(session);
        return false;
    }

    bool success = false;

    if (WinHttpSendRequest(
        request,
        WINHTTP_NO_ADDITIONAL_HEADERS,
        0,
        WINHTTP_NO_REQUEST_DATA,
        0,
        0,
        0) &&
        WinHttpReceiveResponse(request, nullptr))
    {
        DWORD statusCode = 0;
        DWORD statusSize = sizeof(statusCode);

        if (!WinHttpQueryHeaders(
            request,
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX,
            &statusCode,
            &statusSize,
            WINHTTP_NO_HEADER_INDEX))
        {
            std::cerr << "Could not read HTTP status: "
                << GetLastError() << "\n";
        }
        else if (statusCode < 200 || statusCode >= 300)
        {
            std::cerr << "HTTP status: " << statusCode << "\n";
        }
        else
        {
            for (;;)
            {
                DWORD available = 0;

                if (!WinHttpQueryDataAvailable(request, &available))
                {
                    std::cerr << "WinHttpQueryDataAvailable failed: "
                        << GetLastError() << "\n";
                    break;
                }

                if (available == 0)
                {
                    success = true;
                    break;
                }

                std::vector<char> buffer(available);
                DWORD downloaded = 0;

                if (!WinHttpReadData(
                    request,
                    buffer.data(),
                    available,
                    &downloaded))
                {
                    std::cerr << "WinHttpReadData failed: "
                        << GetLastError() << "\n";
                    break;
                }

                response.append(buffer.data(), downloaded);
            }
        }
    }
    else
    {
        std::cerr << "HTTP request failed: " << GetLastError() << "\n";
    }

    WinHttpCloseHandle(request);
    WinHttpCloseHandle(connection);
    WinHttpCloseHandle(session);

    return success;
}


int main(void) {

    char keyBuffer[1024]{};

    DWORD keyLength = GetEnvironmentVariableA(
        "ITS_API_KEY",
        keyBuffer,
        static_cast<DWORD>(sizeof(keyBuffer)));

    // 서울 주변 예시 영역: 경도(longitude), 위도(latitude)
    const std::string minX = "126.90";
    const std::string maxX = "127.10";
    const std::string minY = "37.45";
    const std::string maxY = "37.60";

    std::string url =
        "https://openapi.its.go.kr:9443/trafficInfo?"
        "apiKey=" + std::string(keyBuffer) +
        "&type=all"
        "&drcType=all"
        "&minX=" + minX +
        "&maxX=" + maxX +
        "&minY=" + minY +
        "&maxY=" + maxY +
        "&getType=json";

    // URL을 WinHTTP가 받는 wide string으로 변환
    wchar_t wideUrlBuffer[4096]{};

    int converted = MultiByteToWideChar(
        CP_UTF8,
        0,
        url.c_str(),
        -1,
        wideUrlBuffer,
        static_cast<int>(_countof(wideUrlBuffer)));

    if (converted <= 0)
    {
        std::cerr << "URL conversion failed: " << GetLastError() << "\n";
        return 1;
    }

    std::wstring wideUrl(wideUrlBuffer);
    std::string response;

    if (!HttpGet(wideUrl, response))
        return 1;

    HANDLE file = CreateFileW(
        L"traffic_response.json",
        GENERIC_WRITE,
        0,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);

    if (file == INVALID_HANDLE_VALUE)
    {
        std::cerr << "파일 생성 실패: " << GetLastError() << "\n";
        return 1;
    }

    DWORD written = 0;

    BOOL writeSuccess = WriteFile(
        file,
        response.data(),
        static_cast<DWORD>(response.size()),
        &written,
        nullptr);

    CloseHandle(file);

    if (!writeSuccess)
    {
        std::cerr << "파일 쓰기 실패: " << GetLastError() << "\n";
        return 1;
    }

    std::cout << "응답 " << written
        << " bytes를 traffic_response.json에 저장했습니다.\n";

    return 0;
}