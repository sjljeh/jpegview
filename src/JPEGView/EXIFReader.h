#pragma once

// Signed rational number: numerator/denominator
class SignedRational
{
public:
    SignedRational(int num, int denom)
    {
        Numerator = num;
        Denominator = denom;
    }
    int Numerator;
    int Denominator;
};

// Unsigned rational number: numerator/denominator
class Rational
{
public:
    Rational(unsigned int num, unsigned int denom)
    {
        Numerator = num;
        Denominator = denom;
    }
    unsigned int Numerator;
    unsigned int Denominator;
};

class GPSCoordinate
{
public:
    GPSCoordinate(LPCWSTR reference,
                  double degrees,
                  double minutes,
                  double seconds)
    {
        m_sReference = CString(reference);
        if (minutes == 0.0 && seconds == 0.0)
        {
            minutes = 60 * abs(degrees - (int)degrees);
            degrees = (int)degrees;
        }
        if (seconds == 0.0)
        {
            seconds = 60 * abs(minutes - (int)minutes);
            minutes = (int)minutes;
        }
        Degrees = degrees;
        Minutes = minutes;
        Seconds = seconds;
    }
    LPCWSTR GetReference()
    {
        return m_sReference;
    }
    double Degrees;
    double Minutes;
    double Seconds;

private:
    CString m_sReference;
};

// Reads and parses the EXIF data of JPEG images
class CEXIFReader
{
public:
    // The pApp1Block must point to the APP1 block of the EXIF data, including
    // the APP1 block marker. nBufferSize is the actual size in bytes of the
    // buffer pointed to by pApp1Block. The class does not take ownership of the
    // memory (no copy made), thus the APP1 block must not be deleted while the
    // EXIF reader class is deleted.
    CEXIFReader(void* pApp1Block, int nBufferSize, EImageFormat eImageFormat);
    ~CEXIFReader(void);

    // Parse date string in the EXIF date/time format
    static bool ParseDateString(SYSTEMTIME& date, const CString& str);

public:
    // Camera model, image comment and description. The returned pointers are
    // valid while the EXIF reader is not deleted.
    LPCWSTR GetCameraModel()
    {
        return m_sModel;
    }
    LPCWSTR GetUserComment()
    {
        return m_sUserComment;
    }
    LPCWSTR GetImageDescription()
    {
        return m_sImageDescription;
    }
    LPCWSTR GetSoftware()
    {
        return m_sSoftware;
    }
    LPCWSTR GetArtist()
    {
        return m_sArtist;
    }
    LPCWSTR GetCopyright()
    {
        return m_sCopyright;
    }
    LPCWSTR GetLensMake()
    {
        return m_sLensMake;
    }
    LPCWSTR GetLensModel()
    {
        return m_sLensModel;
    }
    LPCWSTR GetXPTitle()
    {
        return m_sXPTitle;
    }
    LPCWSTR GetXPComment()
    {
        return m_sXPComment;
    }
    LPCWSTR GetXPAuthor()
    {
        return m_sXPAuthor;
    }
    LPCWSTR GetXPKeywords()
    {
        return m_sXPKeywords;
    }
    LPCWSTR GetXPSubject()
    {
        return m_sXPSubject;
    }
    bool GetCameraModelPresent()
    {
        return !m_sModel.IsEmpty();
    }
    bool GetSoftwarePresent()
    {
        return !m_sSoftware.IsEmpty();
    }
    bool GetArtistPresent()
    {
        return !m_sArtist.IsEmpty();
    }
    bool GetCopyrightPresent()
    {
        return !m_sCopyright.IsEmpty();
    }
    bool GetLensMakePresent()
    {
        return !m_sLensMake.IsEmpty();
    }
    bool GetLensModelPresent()
    {
        return !m_sLensModel.IsEmpty();
    }
    bool GetXPTitlePresent()
    {
        return !m_sXPTitle.IsEmpty();
    }
    bool GetXPCommentPresent()
    {
        return !m_sXPComment.IsEmpty();
    }
    bool GetXPAuthorPresent()
    {
        return !m_sXPAuthor.IsEmpty();
    }
    bool GetXPKeywordsPresent()
    {
        return !m_sXPKeywords.IsEmpty();
    }
    bool GetXPSubjectPresent()
    {
        return !m_sXPSubject.IsEmpty();
    }
    // Date-time the picture was taken
    const SYSTEMTIME& GetAcquisitionTime()
    {
        return m_acqDate;
    }
    bool GetAcquisitionTimePresent()
    {
        return m_acqDate.wYear > 1600;
    }
    // Date-time the picture was saved/modified (used by editing software)
    const SYSTEMTIME& GetDateTime()
    {
        return m_dateTime;
    }
    bool GetDateTimePresent()
    {
        return m_dateTime.wYear > 1600;
    }
    // Exposure time
    const Rational& GetExposureTime()
    {
        return m_exposureTime;
    }
    bool GetExposureTimePresent()
    {
        return m_exposureTime.Denominator != 0;
    }
    // Exposure bias
    double GetExposureBias()
    {
        return m_dExposureBias;
    }
    bool GetExposureBiasPresent()
    {
        return m_dExposureBias != UNKNOWN_DOUBLE_VALUE;
    }
    // Flag if flash fired
    bool GetFlashFired()
    {
        return m_bFlashFired;
    }
    bool GetFlashFiredPresent()
    {
        return m_bFlashFlagPresent;
    }
    // Focal length (mm)
    double GetFocalLength()
    {
        return m_dFocalLength;
    }
    bool GetFocalLengthPresent()
    {
        return m_dFocalLength != UNKNOWN_DOUBLE_VALUE;
    }
    // 35mm equivalent focal length (mm)
    int GetFocalLength35mm()
    {
        return m_nFocalLength35mm;
    }
    bool GetFocalLength35mmPresent()
    {
        return m_nFocalLength35mm > 0;
    }
    // Metering mode (EXIF tag 0x9207)
    int GetMeteringMode()
    {
        return m_nMeteringMode;
    }
    bool GetMeteringModePresent()
    {
        return GetMeteringModeString(m_nMeteringMode) != NULL;
    }
    static LPCWSTR GetMeteringModeString(int nMeteringMode);
    // White balance (EXIF tag 0xA403)
    int GetWhiteBalance()
    {
        return m_nWhiteBalance;
    }
    bool GetWhiteBalancePresent()
    {
        return GetWhiteBalanceString(m_nWhiteBalance) != NULL;
    }
    static LPCWSTR GetWhiteBalanceString(int nWhiteBalance);
    // Exposure program (EXIF tag 0x8822)
    int GetExposureProgram()
    {
        return m_nExposureProgram;
    }
    bool GetExposureProgramPresent()
    {
        return GetExposureProgramString(m_nExposureProgram) != NULL;
    }
    static LPCWSTR GetExposureProgramString(int nExposureProgram);
    // Color space (EXIF tag 0xA001: 1=sRGB, 2=Adobe RGB)
    int GetColorSpace()
    {
        return m_nColorSpace;
    }
    bool GetColorSpacePresent()
    {
        return m_nColorSpace == 1 || m_nColorSpace == 2;
    }
    // F-Number
    double GetFNumber()
    {
        return m_dFNumber;
    }
    bool GetFNumberPresent()
    {
        return m_dFNumber != UNKNOWN_DOUBLE_VALUE;
    }
    // ISO speed value
    int GetISOSpeed()
    {
        return m_nISOSpeed;
    }
    bool GetISOSpeedPresent()
    {
        return m_nISOSpeed > 0;
    }
    // Image orientation as detected by sensor, coding according EXIF standard
    // (thus no angle in degrees)
    int GetImageOrientation()
    {
        return m_nImageOrientation;
    }
    bool ImageOrientationPresent()
    {
        return m_nImageOrientation > 0;
    }
    // Thumbnail image information
    bool HasJPEGCompressedThumbnail()
    {
        return m_bHasJPEGCompressedThumbnail;
    }
    int GetJPEGThumbStreamLen()
    {
        return m_nJPEGThumbStreamLen;
    }
    int GetThumbnailWidth()
    {
        return m_nThumbWidth;
    }
    int GetThumbnailHeight()
    {
        return m_nThumbHeight;
    }
    // GPS information
    bool IsGPSInformationPresent()
    {
        return m_pLatitude != NULL && m_pLongitude != NULL;
    }
    bool IsGPSAltitudePresent()
    {
        return m_dAltitude != UNKNOWN_DOUBLE_VALUE;
    }
    GPSCoordinate* GetGPSLatitude()
    {
        return m_pLatitude;
    }
    GPSCoordinate* GetGPSLongitude()
    {
        return m_pLongitude;
    }
    double GetGPSAltitude()
    {
        return m_dAltitude;
    }

    // Sets the image orientation to given value (if tag was present in input
    // stream). Writes to the APP1 block passed in constructor.
    void WriteImageOrientation(int nOrientation);

    // Updates an existing JPEG compressed thumbnail image by given JPEG stream
    // (SOI stripped) Writes to the APP1 block passed in constructor. Make sure
    // that enough memory is allocated for this APP1 block to hold the
    // additional thumbnail data.
    void UpdateJPEGThumbnail(unsigned char* pJPEGStream,
                             int nStreamLen,
                             int nEXIFBlockLenCorrection,
                             CSize sizeThumb);

    // Delete the thumbnail image
    // Writes to the APP1 block passed in constructor.
    void DeleteThumbnail();

public:
    // unknown double value
    static double UNKNOWN_DOUBLE_VALUE;

private:
    CString m_sModel;
    CString m_sUserComment;
    CString m_sImageDescription;
    CString m_sSoftware;
    CString m_sArtist;
    CString m_sCopyright;
    CString m_sLensMake;
    CString m_sLensModel;
    CString m_sXPTitle;
    CString m_sXPComment;
    CString m_sXPAuthor;
    CString m_sXPKeywords;
    CString m_sXPSubject;
    SYSTEMTIME m_acqDate;
    SYSTEMTIME m_dateTime;
    Rational m_exposureTime;
    double m_dExposureBias;
    bool m_bFlashFired;
    bool m_bFlashFlagPresent;
    double m_dFocalLength;
    int m_nFocalLength35mm;
    int m_nMeteringMode;
    int m_nWhiteBalance;
    int m_nExposureProgram;
    int m_nColorSpace;
    double m_dFNumber;
    int m_nISOSpeed;
    int m_nImageOrientation;
    bool m_bHasJPEGCompressedThumbnail;
    int m_nThumbWidth;
    int m_nThumbHeight;
    int m_nJPEGThumbStreamLen;
    GPSCoordinate* m_pLatitude;
    GPSCoordinate* m_pLongitude;
    double m_dAltitude;

    bool m_bLittleEndian;
    uint8* m_pApp1;
    int m_nApp1Size;
    uint8* m_pTagOrientation;
    uint8* m_pLastIFD0;
    uint8* m_pIFD1;
    uint8* m_pLastIFD1;

    void ParseIFD0Tags(uint8* pTIFFHeader,
                       size_t nTIFFSize,
                       uint8* pIFD0,
                       uint8* pLastIFD0,
                       EImageFormat eImageFormat);
    void ParseExifSubIFD(uint8* pTIFFHeader,
                         size_t nTIFFSize,
                         uint8* pIFD0,
                         uint8* pLastIFD0);
    void ParseGPSSubIFD(uint8* pTIFFHeader,
                        size_t nTIFFSize,
                        uint8* pIFD0,
                        uint8* pLastIFD0);
    void ParseIFD1Thumbnail(uint8* pTIFFHeader,
                            size_t nTIFFSize,
                            uint32 nOffsetIFD1);
    GPSCoordinate* ReadGPSCoordinate(uint8* pTIFFHeader,
                                     uint8* pTagLatOrLong,
                                     size_t nTIFFSize,
                                     LPCWSTR reference,
                                     bool bLittleEndian);
};
