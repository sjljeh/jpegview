#pragma once

// For usage in std::unordered_map, hash and equality compare of type LPCTSTR
class CHashCompareLPCTSTR
{
public:
	CHashCompareLPCTSTR() = default;
	size_t operator()(const LPCTSTR& Key) const;
};

class CEqualLPCTSTR
{
public:
	CEqualLPCTSTR() = default;
	bool operator()(const LPCTSTR& _Key1, const LPCTSTR& _Key2) const;
};
