#include "StdAfx.h"
#include "HashCompareLPCTSTR.h"

// the hash function (FNV-1a string hash)
size_t CHashCompareLPCTSTR::operator()(const LPCTSTR& Key) const {
	if (Key == NULL) return 0;
	size_t nHash = sizeof(size_t) == 8 ? (size_t)14695981039346656037ULL : (size_t)2166136261U;
	const size_t nPrime = sizeof(size_t) == 8 ? (size_t)1099511628211ULL : (size_t)16777619U;
	for (LPCTSTR p = Key; *p != 0; ++p) {
		nHash ^= (size_t)(*p);
		nHash *= nPrime;
	}
	return nHash;
}

// equality compare function
bool CEqualLPCTSTR::operator()(const LPCTSTR& _Key1, const LPCTSTR& _Key2) const {
	if (_Key1 == _Key2) return true;
	if (_Key1 == NULL || _Key2 == NULL) return false;
	return _tcscmp(_Key1, _Key2) == 0;
}
