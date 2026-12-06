#pragma once

// For usage in std::unordered_map, hash and equality compare of type LPCWSTR
class CHashCompareLPCWSTR
{
public:
    CHashCompareLPCWSTR() = default;
    size_t operator()(const LPCWSTR& Key) const;
};

class CEqualLPCWSTR
{
public:
    CEqualLPCWSTR() = default;
    bool operator()(const LPCWSTR& _Key1, const LPCWSTR& _Key2) const;
};
