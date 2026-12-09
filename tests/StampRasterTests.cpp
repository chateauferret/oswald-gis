#include "StampRaster.hpp"

#include <tiffio.h>

#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

template <typename F> void expectFailure(F action) {
    try { action(); } catch (const std::exception&) { return; }
    throw std::runtime_error("Expected failure.");
}

struct Fixtures {
    std::filesystem::path dir = std::filesystem::temp_directory_path() /
        ("stamp-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Fixtures() {
        std::filesystem::create_directory(dir);
        std::ofstream ppm(dir / "white.ppm", std::ios::binary);
        ppm << "P6\n2 2\n255\n";
        const std::array<unsigned char, 12> white{255,255,255,255,255,255,
                                                  255,255,255,255,255,255};
        ppm.write(reinterpret_cast<const char*>(white.data()), white.size());
        std::ofstream small(dir / "small.ppm", std::ios::binary);
        small << "P6\n1 1\n255\n";
        small.write(reinterpret_cast<const char*>(white.data()), 3);
        std::ofstream gray(dir / "mask.pgm", std::ios::binary);
        gray << "P5\n2 2\n255\n";
        const std::array<unsigned char, 4> maskPixels{128,128,128,128};
        gray.write(reinterpret_cast<const char*>(maskPixels.data()), maskPixels.size());
        std::ofstream tga(dir / "alpha.tga", std::ios::binary);
        const std::array<unsigned char, 18> header{
            0,0,2,0,0,0,0,0,0,0,0,0,2,0,2,0,32,0x28};
        tga.write(reinterpret_cast<const char*>(header.data()), header.size());
        const std::array<unsigned char, 16> rgba{
            255,255,255,128,255,255,255,128,255,255,255,128,255,255,255,128};
        tga.write(reinterpret_cast<const char*>(rgba.data()), rgba.size());
        TIFF* tif = TIFFOpen((dir / "alpha.tif").string().c_str(), "w");
        check(tif != nullptr, "Cannot create TIFF fixture.");
        TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, 2);
        TIFFSetField(tif, TIFFTAG_IMAGELENGTH, 2);
        TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 4);
        TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
        TIFFSetField(tif, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT);
        TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
        TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
        std::uint16_t extra = EXTRASAMPLE_UNASSALPHA;
        TIFFSetField(tif, TIFFTAG_EXTRASAMPLES, 1, &extra);
        std::array<unsigned char, 8> row{255,255,255,0,255,255,255,128};
        check(TIFFWriteScanline(tif, row.data(), 0, 0) >= 0 &&
              TIFFWriteScanline(tif, row.data(), 1, 0) >= 0, "Cannot write TIFF fixture.");
        TIFFClose(tif);
    }
    ~Fixtures() {
        std::error_code error;
        std::filesystem::remove_all(dir, error);
    }
};

void testRasterAndStamp() {
    Fixtures fixtures;
    const auto white = StampRaster::Load(fixtures.dir / "white.ppm");
    const auto alpha = StampRaster::Load(fixtures.dir / "alpha.tga");
    const auto tiff = StampRaster::Load(fixtures.dir / "alpha.tif");
    const auto small = StampRaster::Load(fixtures.dir / "small.ppm");
    const auto gray = StampRaster::Load(fixtures.dir / "mask.pgm");
    check(white.Width() == 2 && white.Height() == 2 && !white.HasAlpha(),
          "Original image dimensions or alpha detection incorrect.");
    check(alpha.HasAlpha() && tiff.HasAlpha() &&
          std::abs(alpha.Alpha(.5, .5) - 128.0F / 255.0F) < 1e-5F &&
          std::abs(tiff.Alpha(.75, .25) - 128.0F / 255.0F) < 1e-5F &&
          tiff.Alpha(.25, .25) == 0.0F && tiff.Luminance(.25, .25) == 1.0F &&
          std::abs(tiff.Luminance(.5, .5) - 1.0F) < 0.01F,
          "Alpha or unassociated colour was decoded incorrectly.");
    expectFailure([&] { white.Alpha(.5, .5); });
    expectFailure([&] { StampRaster::Load(fixtures.dir / "missing.png"); });

    SphericalGrid grid({1000, 0.0, 17});
    const auto snapshot = grid.GetSnapshot();
    const auto centre = glm::dvec3(snapshot->GetVertices()[0].position);
    StampSettings settings;
    settings.kilometresPerPixel = 2000;
    settings.rangeBetween = 0;
    settings.rangeAnd = 100;
    settings.mask = StampMask::Alpha;
    const RasterStamp stamp(alpha, nullptr, settings, centre, 6371);
    std::vector<float> values(snapshot->GetVertices().size(), 0.0F);
    const auto changed = stamp.Apply(*snapshot, values);
    check(!changed.empty() && std::abs(values[0] - 100.0F * 128 / 255) < 0.01F,
          "Stamp did not apply alpha and mapped luminosity.");
    std::vector<std::uint8_t> noData(values.size(), 0);
    values.assign(values.size(), 500.0F);
    const auto populated = stamp.Apply(*snapshot, values, noData);
    check(!populated.empty() && std::abs(values[0] - 100.0F * 128 / 255) < 0.01F,
          "Stamp used an invalid placeholder as an elevation.");
    settings.rangeAnd = 0;
    const RasterStamp zeroStamp(alpha, nullptr, settings, centre, 6371);
    values.assign(values.size(), 0.0F);
    check(!zeroStamp.Apply(*snapshot, values, noData).empty(),
          "A zero-valued stamp did not report no-data destinations.");
    settings.rangeAnd = 100;
    settings.mask = StampMask::Image;
    const RasterStamp maskStamp(white, &alpha, settings, centre, 6371);
    check(std::abs(maskStamp.Weight(.5, .5) - 1.0F) < 1e-5F,
          "Separate mask should use image luminance.");
    const RasterStamp grayMask(white, &gray, settings, centre, 6371);
    check(std::abs(grayMask.Weight(.5, .5) - 128.0F / 255.0F) < 1e-5F,
          "Separate grayscale mask weight was incorrect.");
    expectFailure([&] { RasterStamp invalid(white, &small, settings, centre, 6371); });
    settings.mask = StampMask::Falloff;
    settings.falloffPercent = 50;
    const RasterStamp falloff(white, nullptr, settings, centre, 6371);
    check(falloff.Weight(0, .5) == 0 && falloff.Weight(.25, .5) == 1 &&
          std::abs(falloff.Weight(.125, .5) - .5F) < 1e-6F,
          "Rectangular falloff is incorrect.");
    settings.mask = StampMask::None;
    settings.operation = NoiseSettings::Operation::Add;
    const RasterStamp additive(white, nullptr, settings, centre, 6371);
    std::vector<float> initial(snapshot->GetVertices().size(), 50.0F);
    additive.Apply(*snapshot, initial);
    check(initial[0] == 150.0F, "Add blend failed.");
    for (const auto [operation, expected] : {
             std::pair{NoiseSettings::Operation::Replace, 100.0F},
             std::pair{NoiseSettings::Operation::Subtract, -50.0F},
             std::pair{NoiseSettings::Operation::Minimum, 50.0F},
             std::pair{NoiseSettings::Operation::Maximum, 100.0F}}) {
        settings.operation = operation;
        const RasterStamp blend(white, nullptr, settings, centre, 6371);
        initial.assign(initial.size(), 50.0F);
        blend.Apply(*snapshot, initial);
        check(initial[0] == expected, "Stamp blend mode produced the wrong value.");
    }
    initial.assign(initial.size(), 0.0F);
    initial[0] = std::numeric_limits<float>::quiet_NaN();
    expectFailure([&] { additive.Apply(*snapshot, initial); });
    check(std::isnan(initial[0]) && initial[1] == 0.0F, "Failed stamp changed elevations.");
    settings.mask = StampMask::Alpha;
    expectFailure([&] { RasterStamp invalid(white, nullptr, settings, centre, 6371); });

    std::vector<float> weights(snapshot->GetVertices().size(), 0.0F);
    weights[0] = 0.25F;
    grid.SetSelectionWeights(weights);
    auto selection = grid.GetSnapshot();
    settings.mask = StampMask::None;
    settings.operation = NoiseSettings::Operation::Replace;
    const RasterStamp selected(white, nullptr, settings, centre, 6371);
    values.assign(values.size(), 0.0F);
    check(selected.Apply(*selection, values).size() == 1 && values[0] == 25.0F,
          "Selection feathering was not applied exactly once.");

    for (const auto projection : {StampProjection::Orthographic,
                                   StampProjection::AzimuthalEquidistant,
                                   StampProjection::Equirectangular}) {
        settings.projection = projection;
        settings.clockwiseDegrees = 37;
        const RasterStamp projected(white, nullptr, settings, centre, 6371);
        values.assign(values.size(), 0.0F);
        projected.Apply(*snapshot, values);
        for (std::size_t i = 0; i < values.size(); ++i) {
            const bool inside = projected.Coordinates(
                glm::dvec3(snapshot->GetVertices()[i].position)).has_value();
            check((values[i] == 100.0F) == inside,
                  "Spatial candidate search missed a projected stamp point.");
        }
    }
}
}

int main() {
    try {
        testRasterAndStamp();
        std::cout << "Stamp raster tests passed.\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
