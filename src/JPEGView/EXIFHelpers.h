#pragma once

class CJPEGImage;
class GPSCoordinate;

namespace EXIFHelpers
{

struct EXIFResult
{
    int NumberOfSucceededFiles;
    int NumberOfFailedFiles;
};

// Sets the modification date of the given file to the given time in UTC
// (Caution!)
bool SetModificationDate(LPCWSTR sFileName, const SYSTEMTIME& time);

// Sets the modification date of the given file to the EXIF date of the given
// image
bool SetModificationDateToEXIF(LPCWSTR sFileName, CJPEGImage* pImage);

// Sets the modification date of the given file to the EXIF date, using GDI+ to
// read the EXIF date
bool SetModificationDateToEXIF(LPCWSTR sFileName);

// Sets the modification date of all JPEG files in the given directory to the
// EXIF date.
EXIFResult SetModificationDateToEXIFAllFiles(LPCWSTR sDirectory);

// Formats GPS latitude/longitude coordinates into a readable DMS string
void FormatGPSCoordinates(CString& sOut,
                          GPSCoordinate* pLatitude,
                          GPSCoordinate* pLongitude);

// Builds the configured map provider URL for the given GPS coordinates
void BuildGPSMapURL(CString& sOut,
                    GPSCoordinate* pLatitude,
                    GPSCoordinate* pLongitude);

// Returns true if the image contains EXIF or RAW GPS coordinates
bool HasGPSCoordinates(CJPEGImage* pImage);

// Opens the configured GPS map URL in the default browser for the given image
bool OpenGPSMapForImage(HWND hWnd, CJPEGImage* pImage);

}  // namespace EXIFHelpers