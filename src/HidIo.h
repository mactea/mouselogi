#pragma once
#include <windows.h>
#include <algorithm>
#include <hidsdi.h>
#include <vector>

namespace hid_io {
inline void CancelAndWait(HANDLE device, OVERLAPPED* io)
{
    CancelIoEx(device,io);
    DWORD transferred = 0;
    GetOverlappedResult(device,io,&transferred,TRUE);
}

inline bool Notification(const std::vector<BYTE>& data, DWORD count, BYTE index, BYTE feature)
{
    return feature && count >= 6 && count <= data.size() && data[0] == 0x11 &&
           data[1] == index && data[2] == feature && data[3] == 0;
}

inline DWORD Remaining(ULONGLONG deadline, ULONGLONG now)
{
    return now >= deadline ? 0 : static_cast<DWORD>((std::min)(deadline-now, 0xfffffffeULL));
}

// One command at a time on a handle. Keep all buffers alive until the pending I/O completes.
inline bool Transfer(HANDLE handle, bool write, BYTE* buffer, DWORD length, DWORD& count, DWORD timeout)
{
    OVERLAPPED io{};
    io.hEvent = CreateEventW(nullptr,TRUE,FALSE,nullptr);
    if (!io.hEvent) return false;
    BOOL ok = write ? WriteFile(handle,buffer,length,&count,&io) : ReadFile(handle,buffer,length,&count,&io);
    if (!ok && GetLastError()==ERROR_IO_PENDING) {
        if (WaitForSingleObject(io.hEvent,timeout)==WAIT_OBJECT_0)
            ok=GetOverlappedResult(handle,&io,&count,FALSE);
        else CancelAndWait(handle,&io);
    }
    CloseHandle(io.hEvent);
    return ok && (write ? count==length : count>0);
}

inline bool Request(HANDLE handle, USHORT inputSize, USHORT outputSize, BYTE index, BYTE feature,
                    BYTE function, const std::vector<BYTE>& params, std::vector<BYTE>* response)
{
    if (handle==INVALID_HANDLE_VALUE || inputSize<7 || outputSize<4 || 4+params.size()>outputSize) return false;
    std::vector<BYTE> request(outputSize,0), reply(inputSize,0);
    request[0]=0x11; request[1]=index; request[2]=feature;
    request[3]=static_cast<BYTE>((function<<4)|0x0A);
    std::copy(params.begin(),params.end(),request.begin()+4);
    HidD_FlushQueue(handle);
    DWORD count=0;
    if (!Transfer(handle,true,request.data(),outputSize,count,1000)) return false;
    const auto deadline=GetTickCount64()+900;
    while (DWORD wait=Remaining(deadline,GetTickCount64())) {
        if (!Transfer(handle,false,reply.data(),inputSize,count,wait)) break;
        if (count<4 || reply[0]!=0x11 || reply[1]!=index) continue;
        if ((reply[2]==feature && reply[3]==request[3]) ||
            (count>=7 && reply[2]==0xFF && reply[3]==feature && reply[4]==request[3])) {
            response->assign(reply.begin(),reply.begin()+count);
            return true;
        }
    }
    return false;
}
}
