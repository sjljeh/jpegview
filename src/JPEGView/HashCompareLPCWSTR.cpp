#include "stdafx.h"
#include "HashCompareLPCWSTR.h"

// the hash function (FNV-1a string hash)
size_t CHashCompareLPCWSTR::operator()(const LPCWSTR& Key) const
{
    if (Key == NULL)
    {
        return 0;
    }
#ifdef _WIN64
    size_t nHash = 14695981039346656037ULL;
    const size_t nPrime = 1099511628211ULL;
#else
    size_t nHash = 2166136261U;
    const size_t nPrime = 16777619U;
#endif
    for (LPCWSTR p = Key; *p != 0; ++p)
    {
        nHash ^= (size_t)(*p);
        nHash *= nPrime;
    }
    return nHash;
}

// equality compare function
bool CEqualLPCWSTR::operator()(const LPCWSTR& _Key1, const LPCWSTR& _Key2) const
{
    if (_Key1 == _Key2)
    {
        return true;
    }
    if (_Key1 == NULL || _Key2 == NULL)
    {
        return false;
    }
    return wcscmp(_Key1, _Key2) == 0;
}
