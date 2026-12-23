#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#include "ElevationRaster.hpp"
#include "StampRaster.hpp"
#include "AtomicFile.hpp"
#include "ColorMap.hpp"
#include "ParallelFor.hpp"
#include <tiffio.h>
#include <png.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cctype>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <memory>
#include <locale>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr int rasterWidth = 2048;
constexpr int rasterHeight = 1024;
constexpr double pi = 3.14159265358979323846;

bool isTiff(const std::filesystem::path& path) {
    auto extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return extension == ".tif" || extension == ".tiff";
}

using Tiff = std::unique_ptr<TIFF, decltype(&TIFFClose)>;

void registerGeoTiffFields(TIFF* image) {
    static char scaleName[] = "ModelPixelScaleTag";
    static char tiepointName[] = "ModelTiepointTag";
    static char keysName[] = "GeoKeyDirectoryTag";
    static char noDataName[] = "GDALNoDataValue";
    const TIFFFieldInfo fields[]{
        {33550, 3, 3, TIFF_DOUBLE, FIELD_CUSTOM, 1, 0, scaleName},
        {33922, 6, 6, TIFF_DOUBLE, FIELD_CUSTOM, 1, 0, tiepointName},
        {34735, TIFF_VARIABLE, TIFF_VARIABLE, TIFF_SHORT, FIELD_CUSTOM, 1, 1, keysName},
        {42113, TIFF_VARIABLE, TIFF_VARIABLE, TIFF_ASCII, FIELD_CUSTOM, 1, 0, noDataName}};
    if (TIFFMergeFieldInfo(image, fields, 4) != 0) {
        throw std::runtime_error("Cannot register GeoTIFF fields.");
    }
}

float luminance(const unsigned char* pixel) {
    return (0.2126F * pixel[0] + 0.7152F * pixel[1] + 0.0722F * pixel[2]) / 255.0F;
}

std::vector<float> loadTiff(const std::filesystem::path& path, int& width, int& height,
                          bool& elevationSamples, std::vector<float>* alpha = nullptr,
                          bool* hasAlpha = nullptr) {
    Tiff image(TIFFOpen(path.string().c_str(), "rh"), TIFFClose);
    if (!image) {
        throw std::runtime_error("Cannot open TIFF: " + path.string());
    }
    registerGeoTiffFields(image.get());
    if (!TIFFReadDirectory(image.get())) {
        throw std::runtime_error("Cannot read TIFF directory: " + path.string());
    }
    std::uint32_t w = 0, h = 0;
    if (!TIFFGetField(image.get(), TIFFTAG_IMAGEWIDTH, &w) ||
        !TIFFGetField(image.get(), TIFFTAG_IMAGELENGTH, &h) ||
        w == 0 || h == 0 || w > 32768 || h > 32768 ||
        std::uint64_t(w) * h > 134'217'728) {
        throw std::runtime_error("TIFF dimensions are invalid or exceed the import limit.");
    }
    std::uint16_t orientation = ORIENTATION_TOPLEFT;
    TIFFGetFieldDefaulted(image.get(), TIFFTAG_ORIENTATION, &orientation);
    if (orientation < ORIENTATION_TOPLEFT || orientation > ORIENTATION_BOTLEFT) {
        throw std::runtime_error("Rotated TIFF orientations are not supported.");
    }
    std::uint16_t sampleFormat = SAMPLEFORMAT_UINT;
    TIFFGetFieldDefaulted(image.get(), TIFFTAG_SAMPLEFORMAT, &sampleFormat);
    width = static_cast<int>(w);
    height = static_cast<int>(h);
    if (sampleFormat == SAMPLEFORMAT_INT || sampleFormat == SAMPLEFORMAT_IEEEFP) {
        const char* noDataText = nullptr;
        const TIFFField* noDataField = TIFFFieldWithTag(image.get(), 42113);
        bool hasNoData = false;
        std::string noDataString;
        if (noDataField && TIFFFieldPassCount(noDataField)) {
            std::uint32_t count = 0;
            if (TIFFFieldReadCount(noDataField) == TIFF_VARIABLE2) {
                hasNoData = TIFFGetField(image.get(), 42113, &count, &noDataText);
            } else {
                std::uint16_t shortCount = 0;
                hasNoData = TIFFGetField(image.get(), 42113, &shortCount, &noDataText);
                count = shortCount;
            }
            if (hasNoData) {
                if (!noDataText || count == 0 || noDataText[count - 1] != '\0') {
                    throw std::runtime_error("TIFF no-data tag is malformed.");
                }
                noDataString.assign(noDataText, count - 1);
            }
        } else if (noDataField) {
            hasNoData = TIFFGetField(image.get(), 42113, &noDataText) && noDataText != nullptr;
            if (hasNoData) noDataString = noDataText;
        }
        float noData = 0.0F;
        if (hasNoData) {
            std::size_t parsed = 0;
            try {
                noData = std::stof(noDataString, &parsed);
            } catch (const std::exception&) {
                throw std::runtime_error("TIFF no-data value is not numeric.");
            }
            if (parsed != noDataString.size() || std::isinf(noData)) {
                throw std::runtime_error("TIFF no-data value must be finite or NaN.");
            }
        }
        if (hasAlpha) *hasAlpha = hasNoData;
        std::uint16_t bits = 0, channels = 0, photometric = 0;
        TIFFGetFieldDefaulted(image.get(), TIFFTAG_BITSPERSAMPLE, &bits);
        TIFFGetFieldDefaulted(image.get(), TIFFTAG_SAMPLESPERPIXEL, &channels);
        TIFFGetField(image.get(), TIFFTAG_PHOTOMETRIC, &photometric);
        if (channels != 1 || photometric != PHOTOMETRIC_MINISBLACK ||
            TIFFIsTiled(image.get()) ||
            (sampleFormat == SAMPLEFORMAT_INT ? bits != 16 : bits != 32)) {
            throw std::runtime_error(
                "Elevation TIFF requires stripped, single-band Int16 or Float32, black-is-zero samples.");
        }
        const auto rowBytes = TIFFScanlineSize(image.get());
        if (rowBytes < static_cast<tmsize_t>(w) * (bits / 8)) {
            throw std::runtime_error("Invalid elevation TIFF scanline size.");
        }
        std::vector<unsigned char> row(static_cast<std::size_t>(rowBytes));
        std::vector<float> result(static_cast<std::size_t>(w) * h);
        if (alpha) alpha->assign(result.size(), 1.0F);
        for (std::uint32_t y = 0; y < h; ++y) {
            if (TIFFReadScanline(image.get(), row.data(), y, 0) < 0) {
                throw std::runtime_error("Cannot decode elevation TIFF: " + path.string());
            }
            for (std::uint32_t x = 0; x < w; ++x) {
                float value;
                if (sampleFormat == SAMPLEFORMAT_INT) {
                    std::int16_t integer;
                    std::memcpy(&integer, row.data() + x * sizeof(integer), sizeof(integer));
                    value = integer;
                } else {
                    std::memcpy(&value, row.data() + x * sizeof(value), sizeof(value));
                }
                const bool valid = !hasNoData ||
                    (std::isnan(noData) ? !std::isnan(value) : value != noData);
                if (valid && (!std::isfinite(value) || value < -32767.0F || value > 32767.0F)) {
                    throw std::runtime_error(
                        "TIFF elevation samples must be finite and in [-32767, 32767]; NoData is not supported.");
                }
                const auto destX = orientation == ORIENTATION_TOPRIGHT ||
                    orientation == ORIENTATION_BOTRIGHT ? w - 1 - x : x;
                const auto destY = orientation == ORIENTATION_BOTLEFT ||
                    orientation == ORIENTATION_BOTRIGHT ? h - 1 - y : y;
                const auto dest = static_cast<std::size_t>(destY) * w + destX;
                result[dest] = valid ? value : 0.0F;
                if (alpha) (*alpha)[dest] = valid ? 1.0F : 0.0F;
            }
        }
        elevationSamples = true;
        return result;
    }
    if (sampleFormat != SAMPLEFORMAT_UINT) {
        throw std::runtime_error("Unsupported TIFF sample format.");
    }
    std::vector<std::uint32_t> rgba(static_cast<std::size_t>(w) * h);
    std::uint16_t extraCount = 0;
    std::uint16_t* extraTypes = nullptr;
    const bool alphaPresent = TIFFGetField(image.get(), TIFFTAG_EXTRASAMPLES,
                                            &extraCount, &extraTypes) &&
        extraCount > 0 && extraTypes != nullptr &&
        std::any_of(extraTypes, extraTypes + extraCount, [](std::uint16_t type) {
            return type == EXTRASAMPLE_ASSOCALPHA || type == EXTRASAMPLE_UNASSALPHA;
        });
    if (hasAlpha) *hasAlpha = alphaPresent;
    if (!TIFFReadRGBAImageOriented(image.get(), w, h, rgba.data(), ORIENTATION_TOPLEFT, 1)) {
        throw std::runtime_error("Cannot decode TIFF: " + path.string());
    }
    std::vector<float> result(rgba.size());
    if (alpha) alpha->resize(rgba.size());
    for (std::size_t i = 0; i < rgba.size(); ++i) {
        unsigned char rgb[]{
            static_cast<unsigned char>(TIFFGetR(rgba[i])),
            static_cast<unsigned char>(TIFFGetG(rgba[i])),
            static_cast<unsigned char>(TIFFGetB(rgba[i]))};
        const float a = static_cast<float>(TIFFGetA(rgba[i])) / 255.0F;
        if (alpha) (*alpha)[i] = a;
        // libtiff's RGBA interface returns associated colour even for unassociated alpha.
        if (alpha && alphaPresent && a > 0.0F) {
            for (auto& channel : rgb) {
                channel = static_cast<unsigned char>(
                    std::min(255.0F, std::round(static_cast<float>(channel) / a)));
            }
        }
        result[i] = luminance(rgb);
    }
    // The RGBA convenience decoder premultiplies colour, losing unassociated RGB at
    // zero alpha. Read common straight-alpha scanlines directly for stamp luminance.
    const bool straightAlpha = alphaPresent &&
        std::find(extraTypes, extraTypes + extraCount, EXTRASAMPLE_UNASSALPHA) !=
            extraTypes + extraCount;
    if (alpha && straightAlpha) {
        std::uint16_t bits = 0, channels = 0, planar = 0, photometric = 0;
        TIFFGetFieldDefaulted(image.get(), TIFFTAG_BITSPERSAMPLE, &bits);
        TIFFGetFieldDefaulted(image.get(), TIFFTAG_SAMPLESPERPIXEL, &channels);
        TIFFGetFieldDefaulted(image.get(), TIFFTAG_PLANARCONFIG, &planar);
        TIFFGetField(image.get(), TIFFTAG_PHOTOMETRIC, &photometric);
        const bool gray16 = bits == 16 && photometric == PHOTOMETRIC_MINISBLACK && channels == 2;
        if (extraCount != 1 || planar != PLANARCONFIG_CONTIG || TIFFIsTiled(image.get()) ||
            !(gray16 || (bits == 8 &&
              ((photometric == PHOTOMETRIC_RGB && channels == 4) ||
               (photometric == PHOTOMETRIC_MINISBLACK && channels == 2))))) {
            throw std::runtime_error(
                "TIFF with unassociated alpha must be stripped, 8-bit RGB/grayscale or 16-bit grayscale.");
        }
        Tiff scanlines(TIFFOpen(path.string().c_str(), "rh"), TIFFClose);
        if (!scanlines) throw std::runtime_error("Cannot reopen stamp TIFF: " + path.string());
        registerGeoTiffFields(scanlines.get());
        if (!TIFFReadDirectory(scanlines.get())) {
            throw std::runtime_error("Cannot read stamp TIFF directory: " + path.string());
        }
        std::vector<unsigned char> row(static_cast<std::size_t>(TIFFScanlineSize(scanlines.get())));
        if (row.size() < static_cast<std::size_t>(w) * channels * (bits / 8)) {
            throw std::runtime_error("Invalid stamp TIFF scanline size.");
        }
        for (std::uint32_t y = 0; y < h; ++y) {
            if (TIFFReadScanline(scanlines.get(), row.data(), y, 0) < 0) {
                throw std::runtime_error("Cannot decode stamp TIFF: " + path.string());
            }
            for (std::uint32_t x = 0; x < w; ++x) {
                const auto destX = orientation == ORIENTATION_TOPRIGHT ||
                    orientation == ORIENTATION_BOTRIGHT ? w - 1 - x : x;
                const auto destY = orientation == ORIENTATION_BOTLEFT ||
                    orientation == ORIENTATION_BOTRIGHT ? h - 1 - y : y;
                const auto index = static_cast<std::size_t>(destY) * w + destX;
                const auto* pixel = row.data() + static_cast<std::size_t>(x) * channels * (bits / 8);
                if (gray16) {
                    std::uint16_t gray, opacity;
                    std::memcpy(&gray, pixel, sizeof(gray));
                    std::memcpy(&opacity, pixel + sizeof(gray), sizeof(opacity));
                    result[index] = gray / 65535.0F;
                    (*alpha)[index] = opacity / 65535.0F;
                } else {
                    result[index] = channels == 4 ? luminance(pixel) : pixel[0] / 255.0F;
                    (*alpha)[index] = pixel[channels - 1] / 255.0F;
                }
            }
        }
    }
    return result;
}

void writeTiff(const std::filesystem::path& path, int width, int height,
               const std::vector<float>& pixels, ElevationRaster::TiffSampleType sampleType,
               const std::vector<unsigned char>& rgb,
               const std::vector<unsigned char>& colorAlpha,
               const std::vector<std::uint8_t>& validity, bool forceAlpha,
               bool grayscale16) {
    Tiff image(TIFFOpen(path.string().c_str(), "w"), TIFFClose);
    if (!image) {
        throw std::runtime_error("Cannot create TIFF output.");
    }
    const bool color = !rgb.empty();
    const bool grayscale = color || sampleType == ElevationRaster::TiffSampleType::Grayscale8;
    const bool integer = sampleType == ElevationRaster::TiffSampleType::Elevation16;
    const bool hasHoles = std::find(validity.begin(), validity.end(), 0) != validity.end();
    const bool alpha = grayscale && (hasHoles || forceAlpha || !colorAlpha.empty());
    const int channels = (color ? 3 : 1) + (alpha ? 1 : 0);
    if (!TIFFSetField(image.get(), TIFFTAG_IMAGEWIDTH, width) ||
        !TIFFSetField(image.get(), TIFFTAG_IMAGELENGTH, height) ||
        !TIFFSetField(image.get(), TIFFTAG_SAMPLESPERPIXEL, channels) ||
        !TIFFSetField(image.get(), TIFFTAG_BITSPERSAMPLE,
                      grayscale ? (grayscale16 ? 16 : 8) : integer ? 16 : 32) ||
        !TIFFSetField(image.get(), TIFFTAG_SAMPLEFORMAT,
                      grayscale ? SAMPLEFORMAT_UINT : integer ? SAMPLEFORMAT_INT : SAMPLEFORMAT_IEEEFP) ||
        !TIFFSetField(image.get(), TIFFTAG_PHOTOMETRIC, color ? PHOTOMETRIC_RGB : PHOTOMETRIC_MINISBLACK) ||
        !TIFFSetField(image.get(), TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT) ||
        !TIFFSetField(image.get(), TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG) ||
        !TIFFSetField(image.get(), TIFFTAG_COMPRESSION, COMPRESSION_LZW) ||
        !TIFFSetField(image.get(), TIFFTAG_ROWSPERSTRIP, TIFFDefaultStripSize(image.get(), 0))) {
        throw std::runtime_error("Cannot configure TIFF output.");
    }
    // GeoTIFF 1.0: pixel-is-area, geographic WGS84; retain sidecars for other readers.
    registerGeoTiffFields(image.get());
    if (alpha) {
        const std::uint16_t extra = EXTRASAMPLE_UNASSALPHA;
        if (!TIFFSetField(image.get(), TIFFTAG_EXTRASAMPLES, 1, &extra)) {
            throw std::runtime_error("Cannot configure TIFF alpha channel.");
        }
    } else if (hasHoles && !TIFFSetField(image.get(), 42113, "-32768")) {
        throw std::runtime_error("Cannot configure TIFF no-data value.");
    }
    const double scale[]{360.0 / width, 180.0 / height, 0};
    const double tiepoint[]{0, 0, 0, -180, 90, 0};
    const std::uint16_t keys[]{
        1, 1, 0, 3,
        1024, 0, 1, 2,
        1025, 0, 1, 1,
        2048, 0, 1, 4326};
    if (!TIFFSetField(image.get(), 33550, scale) ||
        !TIFFSetField(image.get(), 33922, tiepoint) ||
        !TIFFSetField(image.get(), 34735, 16, keys)) {
        throw std::runtime_error("Cannot write GeoTIFF georeferencing.");
    }
    std::vector<unsigned char> grayscaleRow(static_cast<std::size_t>(width) * channels);
    std::vector<std::uint16_t> grayscale16Row(static_cast<std::size_t>(width) * channels);
    std::vector<std::int16_t> integerRow(width);
    std::vector<float> floatRow(width);
    for (int y = 0; y < height; ++y) {
        if (color) {
            for (int x = 0; x < width; ++x) {
                const auto pixel = static_cast<std::size_t>(y) * width + x;
                std::copy_n(rgb.data() + pixel * 3, 3, grayscaleRow.data() + x * channels);
                if (alpha) grayscaleRow[x * channels + 3] = validity[pixel]
                    ? (colorAlpha.empty() ? 255 : colorAlpha[pixel]) : 0;
            }
        } else {
            for (int x = 0; x < width; ++x) {
                const float value = pixels[static_cast<std::size_t>(y) * width + x];
                if (grayscale) {
                    if (grayscale16) {
                        grayscale16Row[x * channels] = static_cast<std::uint16_t>(
                            std::lround((static_cast<double>(value) + 32767.0) / 65534.0 * 65535.0));
                        if (alpha) grayscale16Row[x * channels + 1] =
                            validity[static_cast<std::size_t>(y) * width + x] ? 65535 : 0;
                    } else {
                        grayscaleRow[x * channels] = static_cast<unsigned char>(
                            std::lround((value + 32767.0F) / 65534.0F * 255));
                        if (alpha) grayscaleRow[x * channels + 1] = validity[static_cast<std::size_t>(y) * width + x] ? 255 : 0;
                    }
                } else if (integer) {
                    integerRow[x] = validity[static_cast<std::size_t>(y) * width + x]
                        ? static_cast<std::int16_t>(std::lround(value)) : -32768;
                } else {
                    floatRow[x] = validity[static_cast<std::size_t>(y) * width + x] ? value : -32768.0F;
                }
            }
        }
        void* row = grayscale ? (grayscale16 ? static_cast<void*>(grayscale16Row.data()) :
                                               static_cast<void*>(grayscaleRow.data())) :
            integer ? static_cast<void*>(integerRow.data()) : static_cast<void*>(floatRow.data());
        if (TIFFWriteScanline(image.get(), row, static_cast<std::uint32_t>(y), 0) < 0) {
            throw std::runtime_error("Failed to write TIFF pixels.");
        }
    }
    if (!TIFFWriteDirectory(image.get()) || !TIFFFlush(image.get())) {
        throw std::runtime_error("Failed to finish TIFF output.");
    }
}

float sampleClamped(const std::vector<float>& pixels, int width, int height, double x, double y) {
    x = std::clamp(x, 0.0, static_cast<double>(width - 1));
    y = std::clamp(y, 0.0, static_cast<double>(height - 1));
    const int x0 = static_cast<int>(std::floor(x));
    const int y0 = static_cast<int>(std::floor(y));
    const int x1 = std::min(x0 + 1, width - 1);
    const int y1 = std::min(y0 + 1, height - 1);
    const float tx = static_cast<float>(x - x0);
    const float ty = static_cast<float>(y - y0);
    const auto at = [&](int px, int py) {
        return pixels[static_cast<std::size_t>(py) * width + px];
    };
    return std::lerp(std::lerp(at(x0, y0), at(x1, y0), tx),
                     std::lerp(at(x0, y1), at(x1, y1), tx), ty);
}

} // namespace

std::vector<std::filesystem::path> ElevationRaster::ExportPaths(const std::filesystem::path& path) {
    std::vector<std::filesystem::path> paths{path};
    if (isTiff(path)) {
        auto world = path;
        paths.push_back(world.replace_extension(".tfw"));
        paths.emplace_back(path.string() + ".aux.xml");
    }
    return paths;
}

void ElevationRaster::Export(const std::filesystem::path& path, const SphericalGrid& grid,
                              int width, int height, TiffSampleType tiffSampleType) {
    ExportRaster(path, grid, width, height, tiffSampleType, nullptr, nullptr);
}

void ElevationRaster::Export(const std::filesystem::path& path, const SphericalGrid& grid,
                             int width, int height, TiffSampleType tiffSampleType,
                             RasterComputeBackend& compute,
                             const std::filesystem::path& shaderDirectory) {
    ExportRaster(path, grid, width, height, tiffSampleType, nullptr, nullptr,
                 &compute, shaderDirectory);
}

void ElevationRaster::ExportImage(const std::filesystem::path& path, const SphericalGrid& grid,
                                  const ColorMap& colorMap, const ColorMap* selectionColorMap,
                                  int width, int height) {
    ExportRaster(path, grid, width, height, TiffSampleType::Grayscale8, &colorMap, selectionColorMap);
}

void ElevationRaster::ExportImage(const std::filesystem::path& path, const SphericalGrid& grid,
                                  const ColorMap& colorMap, const ColorMap* selectionColorMap,
                                  int width, int height, RasterComputeBackend& compute,
                                  const std::filesystem::path& shaderDirectory) {
    ExportRaster(path, grid, width, height, TiffSampleType::Grayscale8, &colorMap,
                 selectionColorMap, &compute, shaderDirectory);
}

void ElevationRaster::ExportLayer(const std::filesystem::path& path, const SphericalGrid& grid,
                                  const ColorMap* colorMap, int width, int height,
                                  RasterComputeBackend* compute,
                                  const std::filesystem::path& shaderDirectory,
                                  LayerBitDepth bitDepth) {
    ExportRaster(path, grid, width, height, TiffSampleType::Grayscale8, colorMap, nullptr,
                 compute, shaderDirectory, true, bitDepth);
}

void ElevationRaster::ExportRaster(const std::filesystem::path& path, const SphericalGrid& grid,
                                   int width, int height, TiffSampleType tiffSampleType,
                                   const ColorMap* colorMap, const ColorMap* selectionColorMap,
                                   RasterComputeBackend* compute,
                                   const std::filesystem::path& shaderDirectory,
                                   bool activeLayerOnly, LayerBitDepth bitDepth) {
    ExportPrepared(path, CaptureExport(grid, activeLayerOnly), width, height, tiffSampleType,
                   colorMap, selectionColorMap, compute, shaderDirectory, activeLayerOnly, bitDepth);
}

ElevationRaster::ExportInput ElevationRaster::CaptureExport(const SphericalGrid& grid,
                                                           bool activeLayerOnly) {
    if (!grid.HasActiveLayer()) {
        throw std::logic_error("Activate an elevation layer before exporting.");
    }
    ExportInput input;
    input.snapshot = grid.GetSnapshot();
    input.elevations.resize(input.snapshot->GetVertices().size());
    input.validity.resize(input.elevations.size());
    for (std::size_t i = 0; i < input.elevations.size(); ++i) {
        if (activeLayerOnly) {
            const auto& layer = grid.GetElevationLayer();
            input.validity[i] = layer.HasData(i);
            input.elevations[i] = layer.GetValues()[i];
        } else {
            const auto value = grid.FindActiveCompositedElevation(i);
            input.validity[i] = value.has_value();
            input.elevations[i] = value.value_or(0.0F);
        }
    }
    return input;
}

void ElevationRaster::ExportPrepared(const std::filesystem::path& path, ExportInput input,
                                     int width, int height, TiffSampleType tiffSampleType,
                                     const ColorMap* colorMap, const ColorMap* selectionColorMap,
                                     RasterComputeBackend* compute,
                                     const std::filesystem::path& shaderDirectory,
                                     bool activeLayerOnly, LayerBitDepth bitDepth) {
    if (!input.snapshot || input.elevations.size() != input.snapshot->GetVertices().size() ||
        input.validity.size() != input.elevations.size() ||
        std::any_of(input.validity.begin(), input.validity.end(), [](auto value) { return value > 1; })) {
        throw std::invalid_argument("Export input does not match the terrain.");
    }
    if (width < 2 || width > 8192 || height < 1 || height > 4096 || width != height * 2) {
        throw std::invalid_argument("Export dimensions must be 2:1, up to 8192 by 4096.");
    }
    auto extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    if (extension != ".png" && extension != ".bmp" && extension != ".tga" && !isTiff(path)) {
        throw std::invalid_argument("Export supports PNG, BMP, TGA and TIFF files.");
    }
    if (bitDepth != LayerBitDepth::Grayscale8 && bitDepth != LayerBitDepth::Grayscale16) {
        throw std::invalid_argument("Unsupported layer export bit depth.");
    }
    const bool grayscale16 = activeLayerOnly && bitDepth == LayerBitDepth::Grayscale16;
    if (grayscale16 && (colorMap != nullptr || (extension != ".png" && !isTiff(path)))) {
        throw std::invalid_argument("16-bit grayscale layer export requires PNG or TIFF without a colourmap.");
    }
    if (isTiff(path) && tiffSampleType != TiffSampleType::Grayscale8 &&
        tiffSampleType != TiffSampleType::Elevation16 && tiffSampleType != TiffSampleType::Elevation32) {
        throw std::invalid_argument("Unsupported TIFF sample type.");
    }
    const auto& snapshot = input.snapshot;
    const auto& elevations = input.elevations;
    const auto& vertexValidity = input.validity;
    std::vector<float> pixels(static_cast<std::size_t>(width) * height);
    std::vector<unsigned char> rgb(colorMap == nullptr ? 0 : pixels.size() * 3);
    const bool transparentColor = colorMap != nullptr &&
        (!colorMap->IsOpaque() || (snapshot->HasSelection() && selectionColorMap != nullptr &&
                                  !selectionColorMap->IsOpaque()));
    std::vector<unsigned char> colorAlpha(transparentColor ? pixels.size() : 0);
    std::vector<std::uint8_t> validity(pixels.size(), 1);
    if (compute != nullptr) {
        std::vector<float> selectionWeights;
        selectionWeights.reserve(snapshot->GetVertices().size());
        for (const auto& vertex : snapshot->GetVertices()) {
            selectionWeights.push_back(snapshot->HasSelection()
                ? vertex.selectionWeight : 1.0F);
        }
        if (std::find(vertexValidity.begin(), vertexValidity.end(), 0) != vertexValidity.end()) {
            parallelFor(static_cast<std::size_t>(height), 4, [&](std::size_t row) {
                const double latitude = pi * (0.5 - (row + 0.5) / height);
                const double radial = std::cos(latitude);
                for (int x = 0; x < width; ++x) {
                    const double longitude = 2.0 * pi * ((x + 0.5) / width - 0.5);
                    const glm::dvec3 point(radial * std::cos(longitude),
                                           radial * std::sin(longitude), std::sin(latitude));
                    validity[row * width + x] = vertexValidity[snapshot->FindNearest(point)];
                }
            });
        }
        auto sampled = compute->SampleExport(snapshot, elevations, selectionWeights,
            width, height, colorMap, selectionColorMap, shaderDirectory);
        pixels = std::move(sampled.elevations);
        if (colorMap != nullptr) {
            for (std::size_t i = 0; i < sampled.rgb.size(); ++i) {
                rgb[i * 3] = static_cast<unsigned char>((sampled.rgb[i] >> 16) & 0xFF);
                rgb[i * 3 + 1] = static_cast<unsigned char>((sampled.rgb[i] >> 8) & 0xFF);
                rgb[i * 3 + 2] = static_cast<unsigned char>(sampled.rgb[i] & 0xFF);
                if (transparentColor) colorAlpha[i] = static_cast<unsigned char>(sampled.rgb[i] >> 24);
            }
        }
    } else {
        std::vector<glm::vec4> colors;
        if (colorMap != nullptr) {
            colors.reserve(elevations.size());
            for (std::size_t i = 0; i < elevations.size(); ++i) {
                auto color = colorMap->SampleRgba(elevations[i]);
                if (selectionColorMap != nullptr && snapshot->HasSelection()) {
                    color = glm::mix(selectionColorMap->SampleRgba(elevations[i]), color,
                                     snapshot->GetVertices()[i].selectionWeight);
                }
                colors.push_back(color);
            }
        }
        parallelFor(static_cast<std::size_t>(height), 4, [&](std::size_t row) {
            const int y = static_cast<int>(row);
            const double latitude = pi * (0.5 - (y + 0.5) / height);
            const double radial = std::cos(latitude);
            for (int x = 0; x < width; ++x) {
                const double longitude = 2.0 * pi * ((x + 0.5) / width - 0.5);
                const glm::dvec3 point(radial * std::cos(longitude),
                                       radial * std::sin(longitude), std::sin(latitude));
                const auto site = snapshot->FindNearest(point);
                const auto pixel = static_cast<std::size_t>(y) * width + x;
                pixels[pixel] = elevations[site];
                validity[pixel] = vertexValidity[site];
                if (colorMap != nullptr) {
                    for (int channel = 0; channel < 3; ++channel) {
                        rgb[pixel * 3 + channel] = static_cast<unsigned char>(
                            std::lround(std::clamp(colors[site][channel], 0.0F, 1.0F) * 255));
                    }
                    if (transparentColor) {
                        colorAlpha[pixel] = static_cast<unsigned char>(
                            std::lround(std::clamp(colors[site].a, 0.0F, 1.0F) * 255));
                    }
                }
            }
        });
    }
    AtomicFile file(path);
    if (isTiff(path)) {
        const auto paths = ExportPaths(path);
        AtomicFile worldFile(paths[1]);
        AtomicFile projectionFile(paths[2]);
        writeTiff(file.GetPath(), width, height, pixels, tiffSampleType, rgb, colorAlpha, validity,
                  activeLayerOnly, grayscale16);
        std::ofstream world(worldFile.GetPath());
        world.exceptions(std::ios::failbit | std::ios::badbit);
        world.imbue(std::locale::classic());
        world << std::setprecision(17) << 360.0 / width << "\n0\n0\n" << -180.0 / height
              << '\n' << -180.0 + 180.0 / width << '\n' << 90.0 - 90.0 / height << '\n';
        world.close();
        std::ofstream projection(projectionFile.GetPath());
        projection.exceptions(std::ios::failbit | std::ios::badbit);
        projection << "<PAMDataset>\n  <SRS dataAxisToSRSAxisMapping=\"2,1\">"
                      "GEOGCS[\"WGS 84\",DATUM[\"WGS_1984\",SPHEROID[\"WGS 84\",6378137,"
                      "298.257223563]],PRIMEM[\"Greenwich\",0],UNIT[\"degree\","
                      "0.0174532925199433],AUTHORITY[\"EPSG\",\"4326\"]]"
                      "</SRS>\n</PAMDataset>\n";
        projection.close();
        worldFile.Commit();
        projectionFile.Commit();
        file.Commit();
        return;
    }
    if (grayscale16) {
        std::vector<std::uint16_t> image(pixels.size() * 2);
        for (std::size_t i = 0; i < pixels.size(); ++i) {
            image[i * 2] = validity[i] ? static_cast<std::uint16_t>(
                std::lround((static_cast<double>(pixels[i]) + 32767.0) / 65534.0 * 65535.0)) : 0;
            image[i * 2 + 1] = validity[i] ? 65535 : 0;
        }
        png_image output{};
        output.version = PNG_IMAGE_VERSION;
        output.width = static_cast<png_uint_32>(width);
        output.height = static_cast<png_uint_32>(height);
        output.format = PNG_FORMAT_LINEAR_Y_ALPHA;
        if (!png_image_write_to_file(&output, file.GetPath().string().c_str(), 0,
                                     image.data(), 0, nullptr)) {
            const std::string message = output.message;
            png_image_free(&output);
            throw std::runtime_error("Failed to write 16-bit PNG: " + message);
        }
        png_image_free(&output);
        file.Commit();
        return;
    }
    std::vector<unsigned char> grayscale;
    if (colorMap == nullptr) {
        grayscale.resize(pixels.size());
        std::transform(pixels.begin(), pixels.end(), grayscale.begin(), [](float elevation) {
            return static_cast<unsigned char>(std::lround((elevation + 32767.0F) / 65534.0F * 255));
        });
    }
    const auto& opaqueImage = colorMap == nullptr ? grayscale : rgb;
    const int colorChannels = colorMap == nullptr ? 1 : 3;
    const bool alpha = activeLayerOnly || transparentColor ||
        std::find(validity.begin(), validity.end(), 0) != validity.end();
    const int channels = alpha && extension == ".bmp"
        ? 4 : colorChannels + (alpha ? 1 : 0);
    std::vector<unsigned char> image;
    if (alpha) {
        image.resize(pixels.size() * channels);
        for (std::size_t i = 0; i < pixels.size(); ++i) {
            if (channels == 4 && colorChannels == 1) {
                std::fill_n(image.data() + i * channels, 3, opaqueImage[i]);
            } else {
                std::copy_n(opaqueImage.data() + i * colorChannels, colorChannels,
                            image.data() + i * channels);
            }
            image[i * channels + channels - 1] = validity[i]
                ? (colorAlpha.empty() ? 255 : colorAlpha[i]) : 0;
        }
    } else {
        image = opaqueImage;
    }
    std::ofstream output(file.GetPath(), std::ios::binary);
    if (!output) {
        throw std::runtime_error("Cannot create the exported image.");
    }
    const auto write = [](void* context, void* data, int size) {
        auto& stream = *static_cast<std::ofstream*>(context);
        stream.write(static_cast<const char*>(data), size);
    };
    int result = 0;
    if (extension == ".png") {
        result = stbi_write_png_to_func(write, &output, width, height, channels, image.data(), width * channels);
    } else if (extension == ".bmp") {
        result = stbi_write_bmp_to_func(write, &output, width, height, channels, image.data());
    } else {
        result = stbi_write_tga_to_func(write, &output, width, height, channels, image.data());
    }
    output.close();
    if (!result || !output) {
        throw std::runtime_error("Failed to write the exported image.");
    }
    file.Commit();
}

StampRaster StampRaster::Load(const std::filesystem::path& path) {
    if (path.empty()) {
        throw std::invalid_argument("Stamp raster path must not be empty.");
    }
    StampRaster raster;
    if (isTiff(path)) {
        bool elevations = false;
        raster.luminance_ = loadTiff(path, raster.width_, raster.height_, elevations,
                                     &raster.alpha_, &raster.hasAlpha_);
        if (elevations) {
            for (float& value : raster.luminance_) value = (value + 32767.0F) / 65534.0F;
        }
    } else if (stbi_is_16_bit(path.string().c_str())) {
        int channels = 0;
        using Image16 = std::unique_ptr<stbi_us, decltype(&stbi_image_free)>;
        Image16 image(stbi_load_16(path.string().c_str(), &raster.width_, &raster.height_,
                                   &channels, STBI_rgb_alpha), stbi_image_free);
        if (!image) {
            const char* reason = stbi_failure_reason();
            throw std::runtime_error("Cannot load stamp raster '" + path.string() + "': " +
                                     (reason ? reason : "unknown image error"));
        }
        if (raster.width_ <= 0 || raster.height_ <= 0 || raster.width_ > 32768 ||
            raster.height_ > 32768 ||
            static_cast<std::uint64_t>(raster.width_) * raster.height_ > 134'217'728) {
            throw std::runtime_error("Stamp raster dimensions exceed the import limit.");
        }
        raster.hasAlpha_ = channels == 2 || channels == 4;
        const auto count = static_cast<std::size_t>(raster.width_) * raster.height_;
        raster.luminance_.resize(count);
        raster.alpha_.resize(count);
        for (std::size_t i = 0; i < count; ++i) {
            const auto* pixel = image.get() + i * 4;
            raster.luminance_[i] = (0.2126F * pixel[0] + 0.7152F * pixel[1] +
                                    0.0722F * pixel[2]) / 65535.0F;
            raster.alpha_[i] = pixel[3] / 65535.0F;
        }
    } else {
        int channels = 0;
        using Image = std::unique_ptr<unsigned char, decltype(&stbi_image_free)>;
        Image image(stbi_load(path.string().c_str(), &raster.width_, &raster.height_,
                              &channels, STBI_rgb_alpha), stbi_image_free);
        if (!image) {
            const char* reason = stbi_failure_reason();
            throw std::runtime_error("Cannot load stamp raster '" + path.string() + "': " +
                                     (reason ? reason : "unknown image error"));
        }
        if (raster.width_ <= 0 || raster.height_ <= 0 || raster.width_ > 32768 ||
            raster.height_ > 32768 ||
            static_cast<std::uint64_t>(raster.width_) * raster.height_ > 134'217'728) {
            throw std::runtime_error("Stamp raster dimensions exceed the import limit.");
        }
        raster.hasAlpha_ = channels == 2 || channels == 4;
        const auto count = static_cast<std::size_t>(raster.width_) * raster.height_;
        raster.luminance_.resize(count);
        raster.alpha_.resize(count);
        for (std::size_t i = 0; i < count; ++i) {
            raster.luminance_[i] = luminance(image.get() + i * 4);
            raster.alpha_[i] = static_cast<float>(image.get()[i * 4 + 3]) / 255.0F;
        }
    }
    return raster;
}

float StampRaster::Luminance(double u, double v) const {
    if (!std::isfinite(u) || !std::isfinite(v) || luminance_.empty()) {
        throw std::invalid_argument("Invalid stamp raster coordinates.");
    }
    return sampleClamped(luminance_, width_, height_,
                         std::clamp(u, 0.0, 1.0) * width_ - 0.5,
                         std::clamp(v, 0.0, 1.0) * height_ - 0.5);
}

float StampRaster::Alpha(double u, double v) const {
    if (!std::isfinite(u) || !std::isfinite(v) || !hasAlpha_) {
        throw std::invalid_argument("Stamp raster has no alpha channel or coordinates are invalid.");
    }
    return sampleClamped(alpha_, width_, height_,
                         std::clamp(u, 0.0, 1.0) * width_ - 0.5,
                         std::clamp(v, 0.0, 1.0) * height_ - 0.5);
}

ElevationRaster ElevationRaster::Load(const std::filesystem::path& path) {
    if (path.empty()) {
        throw std::invalid_argument("Raster path must not be empty.");
    }
    int sourceWidth = 0;
    int sourceHeight = 0;
    std::vector<float> sourceLuminosity;
    std::vector<float> sourceValidity;
    bool elevationSamples = false;
    if (isTiff(path)) {
        sourceLuminosity = loadTiff(path, sourceWidth, sourceHeight, elevationSamples,
                                    &sourceValidity);
    } else if (stbi_is_16_bit(path.string().c_str())) {
        int sourceChannels = 0;
        using Image16 = std::unique_ptr<stbi_us, decltype(&stbi_image_free)>;
        Image16 image(stbi_load_16(path.string().c_str(), &sourceWidth, &sourceHeight,
                                   &sourceChannels, STBI_rgb_alpha), stbi_image_free);
        if (!image) {
            const char* reason = stbi_failure_reason();
            throw std::runtime_error("Cannot load raster '" + path.string() + "': " +
                                     (reason ? reason : "unknown image error"));
        }
        const auto count = static_cast<std::size_t>(sourceWidth) * sourceHeight;
        sourceLuminosity.resize(count);
        sourceValidity.resize(count);
        for (std::size_t i = 0; i < count; ++i) {
            const auto* pixel = image.get() + i * 4;
            sourceLuminosity[i] = (0.2126F * pixel[0] + 0.7152F * pixel[1] +
                                   0.0722F * pixel[2]) / 65535.0F;
            sourceValidity[i] = pixel[3] == 0 ? 0.0F : 1.0F;
        }
    } else {
        int sourceChannels = 0;
        using Image = std::unique_ptr<unsigned char, decltype(&stbi_image_free)>;
        Image image(stbi_load(path.string().c_str(), &sourceWidth, &sourceHeight,
                              &sourceChannels, STBI_rgb_alpha), stbi_image_free);
        if (!image) {
            const char* reason = stbi_failure_reason();
            throw std::runtime_error("Cannot load raster '" + path.string() + "': " +
                                     (reason != nullptr ? reason : "unknown image error"));
        }
        if (sourceWidth <= 0 || sourceHeight <= 0 ||
            static_cast<std::size_t>(sourceWidth) >
                std::numeric_limits<std::size_t>::max() / static_cast<std::size_t>(sourceHeight)) {
            throw std::runtime_error("Raster dimensions are invalid or too large.");
        }

        const std::size_t sourcePixels = static_cast<std::size_t>(sourceWidth) * sourceHeight;
        sourceLuminosity.resize(sourcePixels);
        sourceValidity.resize(sourcePixels);
        for (std::size_t i = 0; i < sourcePixels; ++i) {
            sourceLuminosity[i] = luminance(image.get() + i * 4);
            sourceValidity[i] = image.get()[i * 4 + 3] == 0 ? 0.0F : 1.0F;
        }
    }

    ElevationRaster raster;
    raster.width_ = rasterWidth;
    raster.height_ = rasterHeight;
    raster.elevationSamples_ = elevationSamples;
    raster.samples_.resize(static_cast<std::size_t>(rasterWidth) * rasterHeight);
    raster.validity_.resize(raster.samples_.size());
    for (std::size_t i = 0; i < sourceLuminosity.size(); ++i) {
        sourceValidity[i] = sourceValidity[i] > 0.0F ? 1.0F : 0.0F;
        sourceLuminosity[i] *= sourceValidity[i];
    }
    for (int y = 0; y < rasterHeight; ++y) {
        const double sourceY = (static_cast<double>(y) + 0.5) * sourceHeight / rasterHeight - 0.5;
        for (int x = 0; x < rasterWidth; ++x) {
            const double sourceX = (static_cast<double>(x) + 0.5) * sourceWidth / rasterWidth - 0.5;
            const auto index = static_cast<std::size_t>(y) * rasterWidth + x;
            const float coverage = sampleClamped(sourceValidity, sourceWidth, sourceHeight,
                                                 sourceX, sourceY);
            raster.validity_[index] = coverage;
            raster.samples_[index] = coverage > 0.0F
                ? sampleClamped(sourceLuminosity, sourceWidth, sourceHeight, sourceX, sourceY) / coverage
                : 0.0F;
        }
    }
    return raster;
}

float ElevationRaster::SampleLuminosity(double u, double v) const {
    const float value = SampleValue(u, v);
    return elevationSamples_ ? (value + 32767.0F) / 65534.0F : value;
}

float ElevationRaster::SampleValue(double u, double v) const {
    if (width_ <= 0 || height_ <= 0 || samples_.size() !=
        static_cast<std::size_t>(width_) * height_) {
        throw std::logic_error("Raster has not been initialized.");
    }
    if (!std::isfinite(u) || !std::isfinite(v)) {
        throw std::invalid_argument("Raster coordinates must be finite.");
    }

    u -= std::floor(u);
    v = std::clamp(v, 0.0, 1.0);
    const double x = u * width_ - 0.5;
    const double y = v * height_ - 0.5;
    const auto x0Raw = static_cast<long long>(std::floor(x));
    const auto y0Raw = static_cast<long long>(std::floor(y));
    const int x0 = static_cast<int>((x0Raw % width_ + width_) % width_);
    const int x1 = (x0 + 1) % width_;
    const int y0 = static_cast<int>(std::clamp(y0Raw, 0LL, static_cast<long long>(height_ - 1)));
    const int y1 = static_cast<int>(std::clamp(y0Raw + 1, 0LL, static_cast<long long>(height_ - 1)));
    const float tx = static_cast<float>(x - std::floor(x));
    const float ty = static_cast<float>(y - std::floor(y));
    const auto at = [&](int px, int py) {
        const auto i = static_cast<std::size_t>(py) * width_ + px;
        return samples_[i] * validity_[i];
    };
    const auto coverageAt = [&](int px, int py) {
        return validity_[static_cast<std::size_t>(py) * width_ + px];
    };
    const float coverage = std::lerp(std::lerp(coverageAt(x0, y0), coverageAt(x1, y0), tx),
                                     std::lerp(coverageAt(x0, y1), coverageAt(x1, y1), tx), ty);
    const float value = coverage > 0.0F
        ? std::lerp(std::lerp(at(x0, y0), at(x1, y0), tx),
                    std::lerp(at(x0, y1), at(x1, y1), tx), ty) / coverage
        : 0.0F;
    return std::clamp(value,
                      elevationSamples_ ? -32767.0F : 0.0F, elevationSamples_ ? 32767.0F : 1.0F);
}

std::vector<std::uint8_t> ElevationRaster::SampleValidity(const SphericalGridSnapshot& grid) const {
    if (validity_.size() != static_cast<std::size_t>(width_) * height_ || validity_.empty()) {
        throw std::logic_error("Raster has not been initialized.");
    }
    std::vector<std::uint8_t> result;
    result.reserve(grid.GetVertices().size());
    for (const auto& vertex : grid.GetVertices()) {
        const double latitude = std::asin(std::clamp(static_cast<double>(vertex.position.z), -1.0, 1.0));
        const double longitude = std::atan2(static_cast<double>(vertex.position.y),
                                            static_cast<double>(vertex.position.x));
        const double u = longitude / (2.0 * pi) + 0.5;
        const double v = 0.5 - latitude / pi;
        const double x = u * width_ - 0.5;
        const double y = v * height_ - 0.5;
        const auto x0 = static_cast<long long>(std::floor(x));
        const auto y0 = static_cast<long long>(std::floor(y));
        const float tx = static_cast<float>(x - std::floor(x));
        const float ty = static_cast<float>(y - std::floor(y));
        const auto at = [&](long long px, long long py) {
            const auto wrapped = static_cast<std::size_t>((px % width_ + width_) % width_);
            const auto clamped = static_cast<std::size_t>(std::clamp(py, 0LL, static_cast<long long>(height_ - 1)));
            return validity_[clamped * width_ + wrapped];
        };
        const float coverage = std::lerp(std::lerp(at(x0, y0), at(x0 + 1, y0), tx),
                                         std::lerp(at(x0, y0 + 1), at(x0 + 1, y0 + 1), tx), ty);
        result.push_back(coverage > 0.0F ? 1 : 0);
    }
    return result;
}

std::vector<float> ElevationRaster::SampleElevations(const SphericalGridSnapshot& grid) const {
    std::vector<float> elevations;
    elevations.reserve(grid.GetVertices().size());
    for (const auto& vertex : grid.GetVertices()) {
        const double z = std::clamp(static_cast<double>(vertex.position.z), -1.0, 1.0);
        const double latitude = std::asin(z);
        const double longitude = std::atan2(static_cast<double>(vertex.position.y),
                                            static_cast<double>(vertex.position.x));
        const double u = longitude / (2.0 * pi) + 0.5;
        const double v = 0.5 - latitude / pi;
        const float value = SampleValue(u, v);
        elevations.push_back(elevationSamples_ ? value : -32767.0F + value * 65534.0F);
    }
    return elevations;
}

std::vector<float> ElevationRaster::SampleElevations(
    const SphericalGridSnapshot& grid, RasterComputeBackend& compute,
    const std::filesystem::path& shaderDirectory) const {
    if (width_ <= 0 || height_ <= 0 ||
        samples_.size() != static_cast<std::size_t>(width_) * height_) {
        throw std::logic_error("Raster has not been initialized.");
    }
    if (std::any_of(validity_.begin(), validity_.end(), [](float value) { return value < 1.0F; })) {
        return SampleElevations(grid);
    }
    std::vector<float> currentElevations;
    currentElevations.reserve(grid.GetVertices().size());
    for (const auto& vertex : grid.GetVertices()) {
        currentElevations.push_back(vertex.elevation);
    }
    auto snapshot = std::make_shared<SphericalGridSnapshot>(grid, currentElevations);
    return compute.SampleRaster(std::move(snapshot), samples_, width_, height_,
                                elevationSamples_, shaderDirectory);
}
