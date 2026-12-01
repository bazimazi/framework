// serve_win32.h: the Win32 declarations only the dev server uses (task 1B-45): Winsock 2
// (ws2_32.dll, allowed for the dev server by D-02) and Job objects (the browser and all its
// child processes die with the server). Hand-written like src/platform/win32/win32_api.h, which
// it extends; each name is the MSDN one.
#ifndef BMF_SERVE_WIN32_H
#define BMF_SERVE_WIN32_H

#include "../../src/platform/win32/win32_api.h"

// ---------------------------------------------------------------- Winsock 2
typedef u64 SOCKET;                                 // SOCKET (UINT_PTR)
enum {
    WIN32_AF_INET = 2, WIN32_SOCK_STREAM = 1, WIN32_IPPROTO_TCP = 6, WIN32_TCP_NODELAY = 1,
    WIN32_SOMAXCONN = 0x7FFFFFFF,
    WIN32_POLLRDNORM = 0x0100, WIN32_POLLERR = 0x0001, WIN32_POLLHUP = 0x0002, WIN32_POLLNVAL = 0x0004,
    WIN32_SOCKET_ERROR = -1,
    WIN32_INADDR_LOOPBACK = 0x7F000001,
};
#define WIN32_INVALID_SOCKET (~(SOCKET)0)

typedef struct WSADATA {                            // WSADATA (x64 layout)
    u16 wVersion, wHighVersion;
    u16 iMaxSockets, iMaxUdpDg;
    char* lpVendorInfo;
    char szDescription[257];
    char szSystemStatus[129];
} WSADATA;

typedef struct SOCKADDR_IN {                        // sockaddr_in
    i16 sin_family;
    u16 sin_port;                                   // network byte order
    u32 sin_addr;                                   // network byte order
    char sin_zero[8];
} SOCKADDR_IN;

typedef struct WSAPOLLFD {                          // WSAPOLLFD
    SOCKET fd;
    i16 events;
    i16 revents;
} WSAPOLLFD;

BMF_STATIC_ASSERT(sizeof(WSADATA) == 408 && sizeof(SOCKADDR_IN) == 16 && sizeof(WSAPOLLFD) == 16, "winsock struct layout");

WIN32_IMPORT i32    WSAStartup(u16 version, WSADATA* data);                                    // WSAStartup
WIN32_IMPORT i32    WSAGetLastError(void);                                                     // WSAGetLastError
WIN32_IMPORT SOCKET socket(i32 af, i32 type, i32 protocol);                                    // socket
WIN32_IMPORT i32    bind(SOCKET s, const SOCKADDR_IN* name, i32 namelen);                      // bind
WIN32_IMPORT i32    listen(SOCKET s, i32 backlog);                                             // listen
WIN32_IMPORT SOCKET accept(SOCKET s, SOCKADDR_IN* addr, i32* addrlen);                         // accept
WIN32_IMPORT i32    recv(SOCKET s, char* buf, i32 len, i32 flags);                             // recv
WIN32_IMPORT i32    send(SOCKET s, const char* buf, i32 len, i32 flags);                       // send
WIN32_IMPORT i32    closesocket(SOCKET s);                                                     // closesocket
WIN32_IMPORT i32    getsockname(SOCKET s, SOCKADDR_IN* name, i32* namelen);                    // getsockname
WIN32_IMPORT i32    setsockopt(SOCKET s, i32 level, i32 optname, const char* optval, i32 optlen); // setsockopt
WIN32_IMPORT i32    WSAPoll(WSAPOLLFD* fds, u32 count, i32 timeout_ms);                        // WSAPoll

// ---------------------------------------------------------------- Job objects
enum {
    WIN32_JOB_OBJECT_EXTENDED_LIMIT_INFORMATION_CLASS = 9,   // JobObjectExtendedLimitInformation
    WIN32_JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE = 0x2000,
};

typedef struct JOBOBJECT_EXTENDED_LIMIT_INFORMATION {      // JOBOBJECT_EXTENDED_LIMIT_INFORMATION (x64 layout)
    i64 PerProcessUserTimeLimit, PerJobUserTimeLimit;      // JOBOBJECT_BASIC_LIMIT_INFORMATION ...
    u32 LimitFlags;
    u64 MinimumWorkingSetSize, MaximumWorkingSetSize;
    u32 ActiveProcessLimit;
    u64 Affinity;
    u32 PriorityClass, SchedulingClass;                    // ... end
    u64 IoCounters[6];                                     // IO_COUNTERS
    u64 ProcessMemoryLimit, JobMemoryLimit, PeakProcessMemoryUsed, PeakJobMemoryUsed;
} JOBOBJECT_EXTENDED_LIMIT_INFORMATION;
BMF_STATIC_ASSERT(sizeof(JOBOBJECT_EXTENDED_LIMIT_INFORMATION) == 144, "job object struct layout");

WIN32_IMPORT HANDLE CreateJobObjectW(SECURITY_ATTRIBUTES* sa, const WCHAR* name);                  // CreateJobObjectW
WIN32_IMPORT i32    SetInformationJobObject(HANDLE job, i32 info_class, void* info, u32 size);    // SetInformationJobObject
WIN32_IMPORT i32    AssignProcessToJobObject(HANDLE job, HANDLE process);                         // AssignProcessToJobObject
WIN32_IMPORT u32    ResumeThread(HANDLE thread);                                                  // ResumeThread
WIN32_IMPORT u32    GetTempPathW(u32 capacity, WCHAR* out);                                       // GetTempPathW

#endif // BMF_SERVE_WIN32_H
