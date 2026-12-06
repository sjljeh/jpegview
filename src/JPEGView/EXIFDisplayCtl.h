#pragma once

#include "PanelController.h"

class CEXIFDisplay;
class CEXIFReader;
class CRawMetadata;
class CFileList;
class GPSCoordinate;

// Implements functionality of the EXIF display panel
class CEXIFDisplayCtl : public CPanelController
{
public:
    CEXIFDisplayCtl(CMainDlg* pMainDlg, CPanel* pImageProcPanel);
    virtual ~CEXIFDisplayCtl();

    virtual float DimFactor()
    {
        return 0.5f;
    }

    virtual bool IsVisible();
    virtual bool IsActive()
    {
        return m_bVisible;
    }

    virtual void SetVisible(bool bVisible);
    virtual void SetActive(bool bActive);

    virtual void AfterNewImageLoaded();

    virtual bool OnMouseMove(int nX, int nY);
    virtual void OnPrePaintMainDlg(HDC hPaintDC);

private:
    bool m_bVisible;
    CEXIFDisplay* m_pEXIFDisplay;
    CPanel* m_pImageProcPanel;
    int m_nFileNameHeight;

    void FillEXIFDataDisplay();
    void AddImageSummaryFields(const CFileList* pFileList);
    void AddFileModificationDate(const CFileList* pFileList);
    void AddGPSInfo(GPSCoordinate* pLatitude,
                    GPSCoordinate* pLongitude,
                    bool bHasAltitude,
                    double dAltitude);
    void FillEXIFCameraAndExposure(CEXIFReader* pEXIFReader);
    void FillEXIFMetadataTextFields(CEXIFReader* pEXIFReader,
                                    LPCWSTR sActiveComment);
    void FillEXIFReaderFields(CEXIFReader* pEXIFReader,
                              const CFileList* pFileList,
                              LPCWSTR& sComment);
    void FillRawMetadataFields(CRawMetadata* pRawMetaData,
                               const CFileList* pFileList);
    static void OnShowHistogram(void* pContext,
                                int nParameter,
                                CButtonCtrl& sender);
    static void OnClose(void* pContext, int nParameter, CButtonCtrl& sender);
};