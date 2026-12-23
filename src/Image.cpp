/* This file is part of SpringMapConvNG (GPL v2 or later), see the LICENSE file */

#include "Image.h"

#include <cstddef>
#include <cstdint>

CannotLoadImageException::CannotLoadImageException(std::string path)
    : runtime_error(path)
{
}

// Expand rows of RGB (or BGR) samples to 8-bit RGBA. Wider samples keep their
// top 8 bits, as DevIL does.
template <typename T>
static void expandToRGBA(const T* src, size_t pixels, bool bgr, uint8_t* dst)
{
	const int shift = (sizeof(T) - 1) * 8;
	const int r = bgr ? 2 : 0;
	for (size_t i = 0; i < pixels; i++, src += 3, dst += 4) {
		dst[0] = (uint8_t)(src[r] >> shift);
		dst[1] = (uint8_t)(src[1] >> shift);
		dst[2] = (uint8_t)(src[2 - r] >> shift);
		dst[3] = 255;
	}
}

Image::Image()
{
	ilGenImages(1, &image);
	w = 0;
	h = 0;
	d = 0;
	datapointer = NULL;
}
void Image::GetRect(int x, int y, int w, int h, ILenum format, void* dest)
{
	ilBindImage(image);
	ilCopyPixels(x, y, 0, w, h, 1, format, IL_UNSIGNED_BYTE, dest);
}
void Image::GetRect(int x, int y, int w, int h, ILenum format, ILenum type, void* dest)
{
	ilBindImage(image);
	ilCopyPixels(x, y, 0, w, h, 1, format, type, dest);
}
void Image::FlipVertical()
{
	ilBindImage(image);
	iluFlipImage();
}

Image::Image(const char* filename, bool hdrlum)
{

	ilGenImages(1, &image);
	ilBindImage(image);
	if (!ilLoadImage(filename)) {
		throw CannotLoadImageException(std::string(filename));
	}
	if (!hdrlum) {
		ConvertToRGBA();
	} else if (ilGetInteger(IL_IMAGE_BYTES_PER_PIXEL) != 2 || ilGetInteger(IL_IMAGE_FORMAT) != IL_LUMINANCE) {
		ConvertToLUMHDR();
	}
	w = ilGetInteger(IL_IMAGE_WIDTH);
	h = ilGetInteger(IL_IMAGE_HEIGHT);
	d = ilGetInteger(IL_IMAGE_DEPTH);
	datapointer = ilGetData();
}
void Image::Save(const char* filename)
{
	ilBindImage(image);
	ilSaveImage(filename);
}
void Image::AllocateLUM(int x, int y, char* data)
{
	ilBindImage(image);
	ilTexImage(x, y, 1, 1, IL_LUMINANCE, IL_UNSIGNED_BYTE, data);
	datapointer = ilGetData();
	w = ilGetInteger(IL_IMAGE_WIDTH);
	h = ilGetInteger(IL_IMAGE_HEIGHT);
	d = ilGetInteger(IL_IMAGE_DEPTH);
}

void Image::AllocateRGBA(int x, int y, char* data)
{
	ilBindImage(image);
	ilTexImage(x, y, 1, 4, IL_RGBA, IL_UNSIGNED_BYTE, data);
	datapointer = ilGetData();
	w = ilGetInteger(IL_IMAGE_WIDTH);
	h = ilGetInteger(IL_IMAGE_HEIGHT);
	d = ilGetInteger(IL_IMAGE_DEPTH);
}
void Image::Rescale(int x, int y)
{
	ilBindImage(image);
	iluScale(x, y, 1);
	datapointer = ilGetData();
	w = ilGetInteger(IL_IMAGE_WIDTH);
	h = ilGetInteger(IL_IMAGE_HEIGHT);
	d = ilGetInteger(IL_IMAGE_DEPTH);
}

void Image::ConvertToLUM()
{
	ilBindImage(image);
	ilConvertImage(IL_LUMINANCE, IL_UNSIGNED_BYTE);
	datapointer = ilGetData();
}
void Image::ConvertToLUMHDR()
{
	ilBindImage(image);
	ilConvertImage(IL_LUMINANCE, IL_UNSIGNED_SHORT);
	datapointer = ilGetData();
}

void Image::ConvertToRGBA()
{
	ilBindImage(image);
	const ILenum format = ilGetInteger(IL_IMAGE_FORMAT);
	const ILenum type = ilGetInteger(IL_IMAGE_TYPE);
	const bool rgb = format == IL_RGB || format == IL_BGR;
	if (rgb && (type == IL_UNSIGNED_BYTE || type == IL_UNSIGNED_SHORT)) {
		ExpandRGB(format == IL_BGR, type);
	} else {
		ilConvertImage(IL_RGBA, IL_UNSIGNED_BYTE);
	}
	datapointer = ilGetData();
}

// DevIL's own RGB to RGBA conversion works out its buffer size in 32 bits. The
// size wraps when the RGB samples reach 2^30, and DevIL writes past the buffer.
void Image::ExpandRGB(bool bgr, ILenum type)
{
	const ILuint width = ilGetInteger(IL_IMAGE_WIDTH);
	const ILuint height = ilGetInteger(IL_IMAGE_HEIGHT);
	const ILenum origin = ilGetInteger(IL_IMAGE_ORIGIN);
	const void* src = ilGetData();
	const uint64_t pixels = (uint64_t)width * height;
	// DevIL also stores the size of an image in 32 bits
	if (pixels * 4 > UINT32_MAX) {
		throw std::runtime_error("Image is too large: RGBA data must be under 4 GiB");
	}

	ILuint rgba;
	ilGenImages(1, &rgba);
	ilBindImage(rgba);
	if (!ilTexImage(width, height, 1, 4, IL_RGBA, IL_UNSIGNED_BYTE, NULL)) {
		ilDeleteImages(1, &rgba);
		throw std::runtime_error("Not enough memory to convert image to RGBA");
	}
	ilRegisterOrigin(origin);
	if (type == IL_UNSIGNED_SHORT) {
		expandToRGBA((const uint16_t*)src, (size_t)pixels, bgr, ilGetData());
	} else {
		expandToRGBA((const uint8_t*)src, (size_t)pixels, bgr, ilGetData());
	}
	ilDeleteImages(1, &image);
	image = rgba;
	ilBindImage(image);
}
Image::~Image()
{
	ilDeleteImages(1, &image);
}
