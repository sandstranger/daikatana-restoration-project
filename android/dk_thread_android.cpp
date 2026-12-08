/*
 * dk_thread_android.cpp -- user/dk_thread.cpp and user/Swmrg.cpp on Android.
 *
 * Both exist for the Win32 development tools: the path table builder and the debug output window talk to the
 * game through named file mappings, events and semaphores of another process. There is no such process on
 * Android, so the shared memory is never there: reads and writes report "not now", as on a Windows machine
 * without the tool running.
 */
#include <stdio.h>
#include <string.h>
#include "dk_thread.h"

CThreadSync::CThreadSync() { Init("CThreadSyncFileMap", "CThreadSyncObject"); }
CThreadSync::CThreadSync(LPCSTR lpFileMappingName, LPCSTR lpObjectName) { Init(lpFileMappingName, lpObjectName); }
CThreadSync::~CThreadSync() { Destroy(); }

BOOL CThreadSync::Init(LPCSTR lpFileMappingName, LPCSTR lpObjectName)
{
    memset(&g_SWMRG, 0, sizeof(g_SWMRG));
    g_hThread = NULL;
    g_lTerminate = 0;
    SharedFile = NULL;
    SharedMem = NULL;
    String = NULL;
    snprintf(szFileMappingName, sizeof(szFileMappingName), "%s", lpFileMappingName ? lpFileMappingName : "");
    snprintf(szObjectName, sizeof(szObjectName), "%s", lpObjectName ? lpObjectName : "");
    return TRUE;
}

BOOL CThreadSync::CreateFileMap() { return FALSE; }
BOOL CThreadSync::OpenFileForRead() { return FALSE; }
BOOL CThreadSync::OpenFileForWrite() { return FALSE; }
void CThreadSync::CreateEvent() {}
void CThreadSync::OpenEvent() {}
void CThreadSync::CreateThread(PTHREAD_START lpStartAddr) { (void)lpStartAddr; }
void CThreadSync::Destroy() { SharedMem = NULL; String = NULL; }
int CThreadSync::WaitToRead(DWORD dwTimeOut) { (void)dwTimeOut; return 0; }
void CThreadSync::DoneReading() {}
int CThreadSync::WaitToWrite(DWORD dwTimeOut) { (void)dwTimeOut; return 0; }
void CThreadSync::DoneWriting() {}
void CThreadSync::WriteToSharedData(const char *pData) { (void)pData; }
void CThreadSync::ReadSharedData(char *pData) { if (pData) *pData = 0; }
int CThreadSync::CreateFileMap_OpenWrite_CreateEvent() { return FALSE; }
int CThreadSync::CreateFileMap_OpenRead_CreateEvent() { return FALSE; }
int CThreadSync::OpenFileMapForRead_OpenEvent() { return FALSE; }
int CThreadSync::OpenFileMapForWrite_OpenEvent() { return FALSE; }

BOOL SWMRGInitialize(PSWMRG pSWMRG, LPCSTR lpszName, int nFlag)
{
    (void)lpszName;
    (void)nFlag;
    if (pSWMRG)
        memset(pSWMRG, 0, sizeof(*pSWMRG));
    return FALSE;
}

void SWMRGDelete(PSWMRG pSWMRG) { (void)pSWMRG; }
DWORD SWMRGWaitToWrite(PSWMRG pSWMRG, DWORD dwTimeout) { (void)pSWMRG; (void)dwTimeout; return WAIT_TIMEOUT; }
void SWMRGDoneWriting(PSWMRG pSWMRG) { (void)pSWMRG; }
DWORD SWMRGWaitToRead(PSWMRG pSWMRG, DWORD dwTimeout) { (void)pSWMRG; (void)dwTimeout; return WAIT_TIMEOUT; }
void SWMRGDoneReading(PSWMRG pSWMRG) { (void)pSWMRG; }
