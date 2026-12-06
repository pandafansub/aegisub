// Copyright (c) 2009, Amar Takhar <verm@aegisub.org>
//
// Permission to use, copy, modify, and distribute this software for any
// purpose with or without fee is hereby granted, provided that the above
// copyright notice and this permission notice appear in all copies.
//
// THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
// WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
// MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
// ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
// WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
// ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
// OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.

#include <cstdlib>
#include <initializer_list>
#include <utility>

#include "bitmap.h"
#include "default_config.h"

class wxBitmap;
class wxBitmapBundle;
class wxIcon;
class wxIconBundle;

wxBitmap libresrc_getimage(const unsigned char *image, size_t size, double scale=1.0, int dir=0);
wxIcon libresrc_geticon(const unsigned char *image, size_t size);
#define GETIMAGE(a) libresrc_getimage(a, sizeof(a))
#define GETIMAGEDIR(a, s, d) libresrc_getimage(a, sizeof(a), s, d)

using libresrc_images = std::initializer_list<std::pair<const unsigned char *, size_t>>;
#define LIBRESRC_SIZES(a) { \
	{a##_16, sizeof(a##_16)}, {a##_24, sizeof(a##_24)}, {a##_32, sizeof(a##_32)}, \
	{a##_48, sizeof(a##_48)}, {a##_64, sizeof(a##_64)} }

/// The sizes of an image from `size` pixels up, for wxWidgets to pick the one
/// that matches the screen's DPI instead of scaling a single one
wxBitmapBundle libresrc_getbundle(int size, libresrc_images images, int dir = 0);
#define GETBUNDLE(a, size) libresrc_getbundle(size, LIBRESRC_SIZES(a))
#define GETBUNDLEDIR(a, size, d) libresrc_getbundle(size, LIBRESRC_SIZES(a), d)

/// A window icon in its sizes, from `a`_16 up
wxIconBundle libresrc_geticons(libresrc_images images);
#define GETICONS(a) libresrc_geticons(LIBRESRC_SIZES(a))

#define GET_DEFAULT_CONFIG(a) std::make_pair(reinterpret_cast<const char *>(a), sizeof(a))
