
#include "stdafx.h"
#include "WorkThread.h"
#include <process.h>

/////////////////////////////////////////////////////////////////////////////////////////////
// Public
/////////////////////////////////////////////////////////////////////////////////////////////

CWorkThread::CWorkThread(bool bCoInitialize) : m_csList{}, m_bTerminate(false)
{
    m_bCoInitialize = bCoInitialize;
    ::InitializeCriticalSection(&m_csList);
    m_wakeUp = ::CreateEvent(0, TRUE, FALSE, NULL);

    m_hThread = (HANDLE)_beginthreadex(NULL, 0, ThreadFunc, this, 0, NULL);
}

CWorkThread::~CWorkThread(void)
{
    Terminate();
    for (std::list<CRequestBase*>::iterator iter = m_requestList.begin();
         iter != m_requestList.end(); ++iter)
    {
        delete *iter;
    }
    m_requestList.clear();
    ::DeleteCriticalSection(&m_csList);
    if (m_wakeUp != NULL)
    {
        ::CloseHandle(m_wakeUp);
    }
}

void CWorkThread::ProcessAndWait(CRequestBase* pRequest)
{
    bool bCreateEvent = pRequest->EventFinished == NULL;
    if (bCreateEvent)
    {
        pRequest->EventFinished = ::CreateEvent(0, TRUE, FALSE, NULL);
    }

    ProcessAsync(pRequest);
    ::WaitForSingleObject(pRequest->EventFinished, INFINITE);

    if (bCreateEvent)
    {
        ::CloseHandle(pRequest->EventFinished);
    }
    pRequest->Deleted =
        true;  // make sure the request is removed from the queue
}

void CWorkThread::ProcessAsync(CRequestBase* pRequest)
{
    ::EnterCriticalSection(&m_csList);
    m_requestList.push_back(pRequest);
    ::LeaveCriticalSection(&m_csList);

    // there is something to process now
    ::SetEvent(m_wakeUp);
}

void CWorkThread::Terminate()
{
    m_bTerminate = true;
    if (m_hThread != NULL)
    {
        ::SetEvent(m_wakeUp);
        ::WaitForSingleObject(m_hThread, INFINITE);
        ::CloseHandle(m_hThread);
        m_hThread = NULL;
    }
}

void CWorkThread::Abort()
{
    m_bTerminate = true;
    try
    {
        if (m_hThread != NULL)
        {
            ::SetEvent(m_wakeUp);
            if (WAIT_TIMEOUT == ::WaitForSingleObject(m_hThread, 100))
            {
                ::TerminateThread(m_hThread, 1);
                ::WaitForSingleObject(m_hThread, 100);
            }
            ::CloseHandle(m_hThread);
            m_hThread = NULL;
        }
    }
    catch (...)
    {
        // do not crash
    }
}

/////////////////////////////////////////////////////////////////////////////////////////////
// Private
/////////////////////////////////////////////////////////////////////////////////////////////

unsigned int __stdcall CWorkThread::ThreadFunc(void* arg)
{
    CWorkThread* thisPtr = (CWorkThread*)arg;
    if (thisPtr->m_bCoInitialize)
    {
        ::CoInitialize(NULL);
    }
    do
    {
        ::EnterCriticalSection(&thisPtr->m_csList);

        // Delete the requests marked for deletion from request queue
        DeleteAllRequestsMarkedForDeletion(thisPtr);

        // search a request that is not yet processed
        CRequestBase* requestHandled = NULL;
        int nNumUnprocessedRequests = 0;
        std::list<CRequestBase*>::iterator iter;
        for (iter = thisPtr->m_requestList.begin();
             iter != thisPtr->m_requestList.end(); iter++)
        {
            if ((*iter)->Processed == false)
            {
                requestHandled = *iter;
                nNumUnprocessedRequests++;
            }
        }

        ::LeaveCriticalSection(&thisPtr->m_csList);

        // process this request
        if (requestHandled != NULL)
        {
            thisPtr->ProcessRequest(*requestHandled);
            requestHandled->Processed = true;

            // signal end of processing
            if (requestHandled->EventFinished != NULL)
            {
                if (requestHandled->EventFinishedCounter == NULL)
                {
                    ::SetEvent(requestHandled->EventFinished);
                }
                else
                {
                    LONG nNewValue = ::InterlockedDecrement(
                        requestHandled->EventFinishedCounter);
                    if (nNewValue <= 0)
                    {
                        ::SetEvent(requestHandled->EventFinished);
                    }
                }
            }
            if (!thisPtr->m_bTerminate)
            {
                thisPtr->AfterFinishProcess(*requestHandled);
            }
            nNumUnprocessedRequests--;
        }

        // if there are no more requests, sleep until woke up
        if (nNumUnprocessedRequests == 0 && !thisPtr->m_bTerminate)
        {
            ::WaitForSingleObject(thisPtr->m_wakeUp, INFINITE);
            ::ResetEvent(thisPtr->m_wakeUp);
        }
    } while (!thisPtr->m_bTerminate);
    if (thisPtr->m_bCoInitialize)
    {
        ::CoUninitialize();
    }
    return 0;
}

void CWorkThread::DeleteAllRequestsMarkedForDeletion(CWorkThread* thisPtr)
{
    std::list<CRequestBase*>::iterator iter = thisPtr->m_requestList.begin();
    while (iter != thisPtr->m_requestList.end())
    {
        if ((*iter)->Deleted)
        {
            delete *iter;
            iter = thisPtr->m_requestList.erase(iter);
        }
        else
        {
            ++iter;
        }
    }
}
