#include "stdafx.h"
#include "ReaderBMP.h"
#include "JPEGImage.h"
#include "Helpers.h"
#include "BasicProcessing.h"
#include "MaxImageDef.h"

//////////////////////////////////////////////////////////////////////////////////
// BITMAP reading

struct BMHEADER {
	unsigned short int type;                 /* Magic identifier            */
	unsigned int size;                       /* File size in bytes          */
	unsigned short int reserved1, reserved2;
	unsigned int offset;                     /* Offset to image data, bytes */
};

struct BMINFOHEADER {
	unsigned int size;               /* Header size in bytes      */
	int width,height;                /* Width and height of image */
	unsigned short int planes;       /* Number of color planes    */
	unsigned short int bits;         /* Bits per pixel            */
	unsigned int compression;        /* Compression type          */
	unsigned int imagesize;          /* Image size in bytes       */
	int xresolution,yresolution;     /* Pixels per meter          */
	unsigned int ncolors;            /* Number of colors          */
	unsigned int importantcolors;    /* Important colors          */
};

static bool ReadUShort(FILE* file, uint16* pUShort) {
	return fread(pUShort, sizeof(uint16), 1, file) == 1;
}

static bool ReadUInt(FILE* file, uint32* pUInt) {
	return fread(pUInt, sizeof(uint32), 1, file) == 1;
}

CJPEGImage* CReaderBMP::ReadBmpImage(LPCTSTR strFileName, bool& bOutOfMemory) {
	BMHEADER header = {};
	BMINFOHEADER infoheader = {};
	FILE *fptr;

	bOutOfMemory = false;

	/* Open file */
	if ((fptr = _tfopen(strFileName,_T("rb"))) == NULL) {
		return NULL;
	}

	/* Read the header */
	if (!ReadUShort(fptr, &header.type) ||
		!ReadUInt(fptr, &header.size) ||
		!ReadUShort(fptr, &header.reserved1) ||
		!ReadUShort(fptr, &header.reserved2) ||
		!ReadUInt(fptr, &header.offset) ||
		header.type != 0x4D42) {
		fclose(fptr);
		return NULL;
	}

	/* Read and check the information header */
	if (fread(&infoheader, sizeof(BMINFOHEADER), 1, fptr) != 1 || infoheader.size < sizeof(BMINFOHEADER)) {
		fclose(fptr);
		return NULL;
	}
	/* Only uncompressed BI_RGB 8, 24 and 32 bpp */
	if (infoheader.compression != BI_RGB || (infoheader.bits != 24 && infoheader.bits != 32 && infoheader.bits != 8)) {
		fclose(fptr);
		return NULL;
	}
	/* Not too big files */
	if (infoheader.width <= 0 || (unsigned int)infoheader.width > MAX_IMAGE_DIMENSION || infoheader.height == INT_MIN || (unsigned int)abs(infoheader.height) > MAX_IMAGE_DIMENSION) {
		fclose(fptr);
		return NULL;
	}
	if ((double)infoheader.width * abs(infoheader.height) > MAX_IMAGE_PIXELS) {
		fclose(fptr);
		bOutOfMemory = true;
		return NULL;
	}

	// read palette for 8 bpp DIBs
	uint8 palette[4*256] = {};
	if (infoheader.bits == 8) {
		if (_fseeki64(fptr, (long long)infoheader.size + 14LL, SEEK_SET) != 0) {
			fclose(fptr);
			return NULL;
		}
		unsigned int nPaletteColors = (infoheader.ncolors == 0 || infoheader.ncolors > 256) ? 256 : infoheader.ncolors;
		if (fread(palette, 4, nPaletteColors, fptr) != nPaletteColors) {
			fclose(fptr);
			return NULL;
		}
	}

	/* Seek to the start of the image data */
	if (_fseeki64(fptr, (long long)header.offset, SEEK_SET) != 0) {
		fclose(fptr);
		return NULL;
	}

	// DIBs are normally stored flipped vertically (meaning they are stored bottom-up)
	bool bFlipped;
	if (infoheader.height < 0) {
		infoheader.height = -infoheader.height;
		bFlipped = false;
	} else {
		bFlipped = true;
	}

	int bytesPerPixel = infoheader.bits/8;
	int paddedWidth = Helpers::DoPadding(infoheader.width*bytesPerPixel, 4);
	long long fileSizeBytes = (long long)infoheader.height*paddedWidth;
	if (fileSizeBytes <= 0 || fileSizeBytes > (long long)MAX_BMP_FILE_SIZE) {
		fclose(fptr);
		bOutOfMemory = fileSizeBytes > (long long)MAX_BMP_FILE_SIZE;
		return NULL; // corrupt or manipulated header
	}

	uint8* pDest = new(std::nothrow) uint8[(size_t)fileSizeBytes];
	if (pDest == NULL) {
		fclose(fptr);
		bOutOfMemory = true;
		return NULL;
	}
	uint8* pStart = bFlipped ? pDest + (size_t)paddedWidth * (size_t)(infoheader.height - 1) : pDest;
	for (int nLine = 0; nLine < infoheader.height; nLine++) {
		if ((size_t)paddedWidth != fread(pStart, 1, paddedWidth, fptr)) {
			delete[] pDest;
			fclose(fptr);
			return NULL;
		}
		pStart = pStart + (bFlipped ? -paddedWidth : paddedWidth);
	}

	// Convert 8 bpp DIBs
	if (infoheader.bits == 8) {
		uint8* pTemp = (uint8*)CBasicProcessing::Convert8bppTo32bppDIB(infoheader.width, infoheader.height, pDest, palette);
		delete[] pDest;
		pDest = pTemp;
		infoheader.bits = 32;
	}

	// The CJPEGImage object gets ownership of the memory in pDest
	CJPEGImage* pImage = (pDest == NULL) ? NULL : new CJPEGImage(infoheader.width, infoheader.height, pDest, NULL, infoheader.bits/8, 
		0, IF_WindowsBMP, false, 0, 1, 0);

	fclose(fptr);

	bOutOfMemory = pImage == NULL;

	return pImage;
}