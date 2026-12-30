#include "SphericalGrid.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <exception>
#include <iostream>
#include <limits>
#include <numbers>
#include <random>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <unordered_set>
#include <vector>

namespace {

void check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

template <class Function>
void expectInvalid(Function function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("Expected std::invalid_argument.");
}

void verifyTopology(const SphericalGridSnapshot& snapshot) {
    const auto& vertices = snapshot.GetVertices();
    const auto& edges = snapshot.GetHalfEdges();
    const auto& indices = snapshot.GetTriangleIndices();
    check(indices.size() == (2 * vertices.size() - 4) * 3, "Incorrect face count.");
    check(edges.size() == indices.size(), "Incorrect half-edge count.");
    check(vertices.size() + indices.size() / 3 == edges.size() / 2 + 2,
          "Euler characteristic is not 2.");
    std::vector<std::size_t> degree(vertices.size(), 0);
    std::vector<std::int32_t> firstEdge(vertices.size(), -1);
    for (std::size_t i = 0; i < edges.size(); ++i) {
        const auto& edge = edges[i];
        check(edge.originVertex >= 0 &&
              static_cast<std::size_t>(edge.originVertex) < vertices.size(),
              "Invalid edge origin.");
        check(edge.nextEdge >= 0 &&
              static_cast<std::size_t>(edge.nextEdge) < edges.size(),
              "Invalid next edge.");
        check(edge.twinEdge >= 0 &&
              static_cast<std::size_t>(edge.twinEdge) < edges.size(),
              "Invalid twin edge.");
        check(edge.faceIndex == static_cast<std::int32_t>(i / 3), "Invalid face index.");
        check(indices[i] == static_cast<std::uint32_t>(edge.originVertex),
              "Render indices disagree with half-edges.");
        const auto& next = edges[edge.nextEdge];
        const auto& third = edges[next.nextEdge];
        const auto& twin = edges[edge.twinEdge];
        check(next.faceIndex == edge.faceIndex && third.faceIndex == edge.faceIndex &&
              third.nextEdge == static_cast<std::int32_t>(i), "Invalid triangle cycle.");
        check(twin.twinEdge == static_cast<std::int32_t>(i), "Twins are not reciprocal.");
        check(twin.originVertex == next.originVertex &&
              edges[twin.nextEdge].originVertex == edge.originVertex,
              "Twin endpoints are not reversed.");
        ++degree[edge.originVertex];
        firstEdge[edge.originVertex] = static_cast<std::int32_t>(i);
        if (i % 3 == 0) {
            const glm::dvec3 a(vertices[edge.originVertex].position);
            const glm::dvec3 b(vertices[next.originVertex].position);
            const glm::dvec3 c(vertices[third.originVertex].position);
            check(glm::dot(glm::cross(b - a, c - a), a) > 0.0,
                  "Triangle is degenerate or inward-facing.");
        }
    }
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        check(degree[i] >= 3, "Vertex missing from closed topology.");
        auto edgeIndex = firstEdge[i];
        for (std::size_t step = 0; step < degree[i]; ++step) {
            check(edges[edgeIndex].originVertex == static_cast<std::int32_t>(i),
                  "Vertex fan traversal changed origin.");
            edgeIndex = edges[edges[edgeIndex].twinEdge].nextEdge;
            check(step + 1 == degree[i] || edgeIndex != firstEdge[i],
                  "Vertex fan closed before visiting all incident faces.");
        }
        check(edgeIndex == firstEdge[i], "Vertex fan is not closed.");
    }
}

void verifyGeometry(const SphericalGridSnapshot& snapshot) {
    const auto& options = snapshot.GetOptions();
    const auto& vertices = snapshot.GetVertices();
    check(vertices.size() == options.pointCount, "Incorrect vertex count.");
    std::array<std::size_t, 8> latitudeBands{};
    for (const auto& vertex : vertices) {
        const glm::dvec3 actual(vertex.position);
        check(std::abs(glm::length(actual) - 1.0) < 1e-6, "Vertex is not on unit sphere.");
        check(vertex.elevation == 0.0F, "Initial elevation is not zero.");
        const auto band = std::min<std::size_t>(7, static_cast<std::size_t>(
            (1.0 - (actual.z + 1.0) * 0.5) * latitudeBands.size()));
        ++latitudeBands[band];
    }
    const double expectedPerBand = static_cast<double>(options.pointCount) /
                                   static_cast<double>(latitudeBands.size());
    const double tolerance = options.pointCount >= 100'000 ? 0.04 : 0.35;
    for (const auto count : latitudeBands) {
        check(std::abs(static_cast<double>(count) - expectedPerBand) <=
                  expectedPerBand * tolerance,
              "Poisson grid is not approximately uniform by spherical area.");
    }

    if (vertices.size() <= 2000) {
        const double minimumSpacing = (0.78 - 0.16 * options.poissonVariability) *
                                      std::sqrt(4.0 * std::numbers::pi / options.pointCount);
        for (std::size_t i = 0; i < vertices.size(); ++i) {
            for (std::size_t j = i + 1; j < vertices.size(); ++j) {
                const glm::dvec3 delta = glm::dvec3(vertices[i].position) -
                                         glm::dvec3(vertices[j].position);
                check(glm::dot(delta, delta) + 1e-10 >= minimumSpacing * minimumSpacing,
                      "Poisson grid contains points inside its minimum spacing.");
            }
        }
    }
}

void verifyQueries(const SphericalGridSnapshot& snapshot) {
    const auto& vertices = snapshot.GetVertices();
    std::mt19937 random(123);
    std::uniform_real_distribution<double> coordinate(-1.0, 1.0);
    for (int trial = 0; trial < 60; ++trial) {
        const auto x = coordinate(random);
        const auto y = coordinate(random);
        const auto z = coordinate(random);
        const glm::dvec3 center = glm::normalize(glm::dvec3(x, y, z));
        const glm::vec3 query(center);
        float bestDistance = std::numeric_limits<float>::infinity();
        std::size_t bestIndex = 0;
        const double angle = (trial % 10) * std::numbers::pi / 9.0;
        std::vector<std::size_t> expectedRadius;
        for (std::size_t i = 0; i < vertices.size(); ++i) {
            const auto delta = vertices[i].position - query;
            const float distance = glm::dot(delta, delta);
            if (distance < bestDistance) {
                bestDistance = distance;
                bestIndex = i;
            }
            const auto point = glm::normalize(glm::dvec3(vertices[i].position));
            const double arc = std::atan2(glm::length(glm::cross(center, point)),
                                          glm::dot(center, point));
            if (arc <= angle) {
                expectedRadius.push_back(i);
            }
        }
        check(snapshot.FindNearest(center * 5.0) == bestIndex,
              "Nearest query disagrees with brute force.");
        check(snapshot.FindWithinRadius(center, angle * 6371.0) == expectedRadius,
              "Arc radius query disagrees with brute force.");
        check(snapshot.FindWithinRadius(center, angle * 100.0, 100.0) == expectedRadius,
              "Custom planet radius query disagrees with brute force.");
    }
    for (std::size_t i = 0; i < vertices.size(); i += 37) {
        check(snapshot.FindNearest(glm::dvec3(vertices[i].position)) == i,
              "Exact point nearest query mismatch.");
    }
    check(snapshot.FindWithinRadius({0, 0, 1}, 0.0).empty(), "Zero radius must not select nearby points.");
    check(snapshot.FindWithinRadius({0, 0, 1}, 1e10).size() == vertices.size(),
          "Radius beyond half circumference must select the entire globe.");

    // All points must lie inside every outward hull plane (spherical Delaunay condition).
    const auto& indices = snapshot.GetTriangleIndices();
    for (std::size_t face = 0; face < indices.size(); face += 3) {
        const auto a = glm::normalize(glm::dvec3(vertices[indices[face]].position));
        const auto b = glm::normalize(glm::dvec3(vertices[indices[face + 1]].position));
        const auto c = glm::normalize(glm::dvec3(vertices[indices[face + 2]].position));
        const auto normal = glm::normalize(glm::cross(b - a, c - a));
        for (const auto& vertex : vertices) {
            check(glm::dot(normal, glm::normalize(glm::dvec3(vertex.position)) - a) <= 1e-10,
                  "Triangle violates convex hull / spherical Delaunay condition.");
        }
    }
}

void verifyValidationAndRegeneration() {
    check(GridOptions{}.pointCount == GridOptions::defaultPointCount &&
          GridOptions::defaultPointCount == GridOptions::minimumPointCount &&
          GridOptions::minimumPointCount == 100'000 &&
          GridOptions::maximumPointCount == 10'000'000,
          "Grid point-count defaults or bounds are incorrect.");
    SphericalGrid grid({1000, 0.0, 1});
    const auto original = grid.GetSnapshot();
    const double nan = std::numeric_limits<double>::quiet_NaN();
    for (const auto count : {std::size_t{0}, std::size_t{999},
                             GridOptions::maximumPointCount + 1}) {
        expectInvalid([&] { grid.GenerateGrid({count, 0.0, 1}); });
    }
    for (const auto variability : {-1.0, 1.1, nan}) {
        expectInvalid([&] { grid.GenerateGrid({1000, variability, 1}); });
    }
    check(grid.GetSnapshot() == original, "Failed regeneration replaced the valid snapshot.");
    expectInvalid([&] { original->FindNearest({0, 0, 0}); });
    expectInvalid([&] { original->FindNearest({nan, 0, 0}); });
    expectInvalid([&] { original->FindWithinRadius({0, 0, 0}, 1); });
    expectInvalid([&] { original->FindWithinRadius({0, 0, 1}, -1); });
    expectInvalid([&] { original->FindWithinRadius({0, 0, 1}, nan); });
    expectInvalid([&] { original->FindWithinRadius({0, 0, 1}, 1, 0); });
    expectInvalid([&] { original->FindWithinRadius({0, 0, 1}, 1, nan); });
    expectInvalid([&] { original->FindNearest({std::numeric_limits<double>::infinity(), 0, 0}); });
    check(original->FindNearest({1e300, 0, 0}) == original->FindNearest({1, 0, 0}),
          "Large finite query direction was not normalized safely.");
    check(original->FindNearest({1e-300, 0, 0}) == original->FindNearest({1, 0, 0}),
          "Small finite query direction was not normalized safely.");

    SphericalGrid oddGrid({1001, 0.0, 42});
    const auto oddSnapshot = oddGrid.GetSnapshot();
        const auto& oddVertices = oddSnapshot->GetVertices();
        const glm::dvec3 boundaryCenter = glm::normalize(glm::dvec3(oddVertices[0].position));
        const glm::dvec3 boundaryPoint = glm::normalize(glm::dvec3(oddVertices[1].position));
        const double boundaryAngle = std::atan2(glm::length(glm::cross(boundaryCenter, boundaryPoint)),
                                  glm::dot(boundaryCenter, boundaryPoint));
        const auto boundaryHit = oddSnapshot->FindWithinRadius(boundaryCenter, boundaryAngle, 1.0);
        check(std::find(boundaryHit.begin(), boundaryHit.end(), 1) != boundaryHit.end(),
            "Inclusive spherical radius excluded a point exactly on its boundary.");
        const auto boundaryMiss = oddSnapshot->FindWithinRadius(boundaryCenter,
                                             boundaryAngle - 1e-10, 1.0);
        check(std::find(boundaryMiss.begin(), boundaryMiss.end(), 1) == boundaryMiss.end(),
            "Spherical radius included a point outside its boundary.");

    std::atomic<bool> stop{false};
    std::atomic<bool> readerFailed{false};
    std::atomic<std::size_t> readCount{0};
    std::jthread reader([&] {
        try {
            while (!stop.load()) {
                const auto snapshot = grid.GetSnapshot();
                const auto index = snapshot->FindNearest({0, 0, 1});
                check(index < snapshot->GetVertices().size(), "Reader saw invalid snapshot.");
                ++readCount;
            }
        } catch (const std::exception&) {
            readerFailed = true;
        }
    });
    for (std::uint32_t seed = 1; seed < 5; ++seed) {
        grid.GenerateGrid({2000, 1.0, seed});
    }
    stop = true;
    reader.join();
    check(!readerFailed && readCount > 0, "Concurrent reader failed.");
    check(original->GetVertices().size() == 1000, "Old snapshot was invalidated.");
    check(original->FindNearest(glm::dvec3(original->GetVertices()[10].position)) == 10,
          "Old snapshot index was invalidated.");

    const auto snapshot = grid.GetSnapshot();
    grid.GenerateGrid(snapshot->GetOptions());
    const auto repeated = grid.GetSnapshot();
    check(snapshot->GetTriangleIndices() == repeated->GetTriangleIndices(),
          "Triangulation is not reproducible.");
    for (std::size_t i = 0; i < snapshot->GetVertices().size(); ++i) {
        check(snapshot->GetVertices()[i].position == repeated->GetVertices()[i].position,
              "Seeded generation is not reproducible.");
    }
    grid.GenerateGrid({2000, 1.0, 99});
    check(grid.GetSnapshot()->GetVertices()[0].position != repeated->GetVertices()[0].position,
            "Changing the seed did not change the Poisson sample.");
    grid.GenerateGrid({2000, 0.0, 99});
    check(grid.GetSnapshot()->GetVertices()[0].position != repeated->GetVertices()[0].position,
            "Changing the seed did not change the Poisson sample.");
}

void verifyAdaptiveRefinementAndCoarsening() {
    SphericalGrid grid({1000, 0.0, 314});
    const auto original = grid.GetSnapshot();
    std::vector<float> elevations(original->GetVertices().size(), 1234.0F);
    grid.SetElevations(elevations);
    std::vector<float> selection(original->GetVertices().size(), 1.0F);
    grid.SetSelectionWeights(selection, true);
    const auto selected = grid.GetSnapshot();

    const auto refined = selected->RefineSelectedRegion(12);
    check(refined != nullptr && refined->GetVertices().size() == selected->GetVertices().size() + 12,
        "Selected-region refinement did not insert the requested bounded point count.");
    verifyTopology(*refined);
    const auto verifyHull = [](const SphericalGridSnapshot& snapshot) {
        const auto& meshVertices = snapshot.GetVertices();
        const auto& meshIndices = snapshot.GetTriangleIndices();
        for (std::size_t face = 0; face < meshIndices.size(); face += 3) {
            const auto a = glm::normalize(glm::dvec3(meshVertices[meshIndices[face]].position));
            const auto b = glm::normalize(glm::dvec3(meshVertices[meshIndices[face + 1]].position));
            const auto c = glm::normalize(glm::dvec3(meshVertices[meshIndices[face + 2]].position));
            const auto normal = glm::normalize(glm::cross(b - a, c - a));
            for (const auto& vertex : meshVertices) {
                check(glm::dot(normal, glm::normalize(glm::dvec3(vertex.position)) - a) <= 1e-9,
                      "Adaptive mesh contains a face that is not on its convex spherical hull.");
            }
        }
    };
    verifyHull(*refined);
    const auto fullyRefined = selected->RefineSelectedRegion();
    check(fullyRefined != nullptr &&
          fullyRefined->GetVertices().size() > selected->GetVertices().size() * 2 &&
          fullyRefined->GetVertices().size() <= selected->GetVertices().size() +
              selected->GetTriangleIndices().size() / 3,
          "Default refinement did not substantially increase the selected density.");
    verifyTopology(*fullyRefined);
    verifyHull(*fullyRefined);
    const auto conservativeCoarsening = selected->CoarsenSelectedRegion();
    check(conservativeCoarsening != nullptr &&
          conservativeCoarsening->GetVertices().size() >= 450 &&
          conservativeCoarsening->GetVertices().size() <= 550,
          "Coarsening an unrefined uniform grid did not regenerate at approximately half density.");
    verifyTopology(*conservativeCoarsening);
    verifyHull(*conservativeCoarsening);
    std::array<std::size_t, 8> pointsPerLatitudeBand{};
    for (const auto& vertex : conservativeCoarsening->GetVertices()) {
        const auto band = std::min<std::size_t>(7, static_cast<std::size_t>(
            (1.0 - (static_cast<double>(vertex.position.z) + 1.0) * 0.5) * 8.0));
        ++pointsPerLatitudeBand[band];
    }
    check(std::all_of(pointsPerLatitudeBand.begin(), pointsPerLatitudeBand.end(),
                      [](std::size_t count) { return count > 20; }),
          "Regenerated coarsening left whole latitude bands undersampled.");

        std::vector<float> regionalSelection(selected->GetVertices().size(), 0.0F);
        std::vector<float> taggedElevations(selected->GetVertices().size());
        const auto& originalVertices = selected->GetVertices();
        for (std::size_t i = 0; i < originalVertices.size(); ++i) {
            regionalSelection[i] = originalVertices[i].position.z > 0.55F ? 1.0F : 0.0F;
            taggedElevations[i] = static_cast<float>(i) / 10000.0F;
        }
        grid.SetElevations(taggedElevations);
        grid.SetSelectionWeights(regionalSelection, true);
        const auto regionalBefore = grid.GetSnapshot();
        const auto regionalAfter = regionalBefore->CoarsenSelectedRegion(1.0F);
        check(regionalAfter != nullptr, "Regional coarsening did not change a selected flat region.");
        verifyTopology(*regionalAfter);
        bool generatedSelectedPoints = false;
        std::vector<glm::dvec3> fixedBoundary;
        for (std::size_t i = 0; i < regionalBefore->GetVertices().size(); ++i) {
            const auto& vertex = regionalBefore->GetVertices()[i];
            bool boundary = false;
            for (const auto& edge : regionalBefore->GetHalfEdges()) {
                if (edge.originVertex != static_cast<std::int32_t>(i)) {
                    continue;
                }
                const auto neighbor = static_cast<std::size_t>(
                    regionalBefore->GetHalfEdges()[static_cast<std::size_t>(edge.nextEdge)].originVertex);
                boundary |= regionalBefore->GetVertices()[neighbor].selectionWeight < 0.5F;
            }
            if (vertex.selectionWeight < 0.5F || boundary) {
                fixedBoundary.emplace_back(glm::normalize(glm::dvec3(vertex.position)));
            }
        }
        for (const auto& afterVertex : regionalAfter->GetVertices()) {
            const auto original = std::find_if(regionalBefore->GetVertices().begin(),
                                               regionalBefore->GetVertices().end(),
                [&](const GridVertex& vertex) { return vertex.position == afterVertex.position; });
            if (original == regionalBefore->GetVertices().end()) {
                check(afterVertex.selectionWeight == 1.0F,
                      "Regeneration inserted a point on or outside the selected-region seam.");
                const auto point = glm::normalize(glm::dvec3(afterVertex.position));
                for (const auto& fixed : fixedBoundary) {
                    const double distance = std::atan2(glm::length(glm::cross(point, fixed)),
                                                      glm::dot(point, fixed));
                    check(distance > 0.04,
                          "Regenerated point is packed too tightly against the fixed selection boundary.");
                }
                generatedSelectedPoints = true;
            }
        }
        for (std::size_t i = 0; i < regionalBefore->GetVertices().size(); ++i) {
            bool boundary = false;
            for (const auto& edge : regionalBefore->GetHalfEdges()) {
                if (edge.originVertex != static_cast<std::int32_t>(i)) {
                    continue;
                }
                const auto neighbor = static_cast<std::size_t>(
                    regionalBefore->GetHalfEdges()[static_cast<std::size_t>(edge.nextEdge)].originVertex);
                boundary |= regionalBefore->GetVertices()[neighbor].selectionWeight < 0.5F;
            }
            if (regionalBefore->GetVertices()[i].selectionWeight < 0.5F || boundary) {
                check(std::any_of(regionalAfter->GetVertices().begin(), regionalAfter->GetVertices().end(),
                    [&](const GridVertex& vertex) { return vertex.position == regionalBefore->GetVertices()[i].position; }),
                    "Selected-region regeneration moved or removed its fixed exterior/boundary ring.");
            }
        }
        check(generatedSelectedPoints, "Selected-region coarsening did not generate replacement samples.");
    check(refined->HasSelection(), "Refinement discarded the active selection state.");
    for (std::size_t i = 0; i < selected->GetVertices().size(); ++i) {
      check(refined->GetVertices()[i].position == selected->GetVertices()[i].position &&
          refined->GetVertices()[i].elevation == 1234.0F &&
          refined->GetVertices()[i].selectionWeight == 1.0F,
          "Refinement changed an existing vertex or its attributes.");
    }
    for (std::size_t i = selected->GetVertices().size(); i < refined->GetVertices().size(); ++i) {
      check(std::abs(glm::length(glm::dvec3(refined->GetVertices()[i].position)) - 1.0) < 1e-7 &&
          refined->GetVertices()[i].elevation == 1234.0F &&
          refined->GetVertices()[i].selectionWeight == 1.0F,
          "Newly refined vertices were not projected or attribute-interpolated correctly.");
    }
    check(selected->GetVertices().size() == 1000,
        "Refinement mutated the original immutable snapshot.");

        const auto limitedCoarsening = refined->CoarsenSelectedRegion(0.0F, 8);
        check(limitedCoarsening != nullptr &&
            limitedCoarsening->GetVertices().size() == refined->GetVertices().size() - 8,
            "Uniform selected-region coarsening did not honor its explicit removal limit.");
        verifyTopology(*limitedCoarsening);
        const auto coarsened = refined->CoarsenSelectedRegion();
        check(coarsened != nullptr && coarsened->GetVertices().size() == selected->GetVertices().size(),
            "Coarsening did not remove refinement-created vertices and restore the prior grid density.");
    verifyTopology(*coarsened);
    verifyHull(*coarsened);
    check(coarsened->HasSelection(), "Coarsening discarded the active selection state.");
        for (std::size_t i = 0; i < coarsened->GetVertices().size(); ++i) {
          check(coarsened->GetVertices()[i].position == selected->GetVertices()[i].position &&
              coarsened->GetVertices()[i].elevation == selected->GetVertices()[i].elevation &&
              coarsened->GetVertices()[i].selectionWeight == selected->GetVertices()[i].selectionWeight,
              "Refine-then-coarsen did not preserve the original sites and attributes.");
    }
    check(refined->GetVertices().size() == 1012,
        "Coarsening mutated the prior immutable snapshot.");

    std::vector<float> noSelection(selected->GetVertices().size(), 0.0F);
    grid.SetSelectionWeights(noSelection, false);
    const auto unselected = grid.GetSnapshot();
    check(!unselected->RefineSelectedRegion() && !unselected->CoarsenSelectedRegion(),
        "Adaptive mesh edits ran without an active selection.");
        std::vector<float> sparseSelection(unselected->GetVertices().size(), 0.0F);
        sparseSelection[0] = 1.0F;
        grid.SetSelectionWeights(sparseSelection, true);
        const auto sparseRefinement = grid.GetSnapshot()->RefineSelectedRegion(1);
        check(sparseRefinement != nullptr &&
                    sparseRefinement->GetVertices().size() == unselected->GetVertices().size() + 1,
                    "A localized single-vertex selection did not seed regional refinement.");
    expectInvalid([&] {
        selected->RefineSelectedRegion(GridOptions::maximumPointCount + 1);
    });
    expectInvalid([&] { selected->CoarsenSelectedRegion(-1.0F); });
}

void verifyCoarsenThenRefineDensity() {
    SphericalGrid grid({4000, 0.0, 314});
    std::vector<float> selection;
    for (const auto& vertex : grid.GetSnapshot()->GetVertices()) {
        selection.push_back(vertex.position.z > 0.2F ? 1.0F : 0.0F);
    }
    grid.SetSelectionWeights(selection, true);
    const auto coarse = grid.GetSnapshot()->CoarsenSelectedRegion();
    check(coarse != nullptr, "Regional coarsening failed.");
    const auto refined = coarse->RefineSelectedRegion();
    check(refined != nullptr, "Refinement after regional coarsening failed.");
    verifyTopology(*coarse);
    verifyTopology(*refined);

    std::size_t borderCount = 0;
    std::size_t interiorCount = 0;
    for (const auto& vertex : refined->GetVertices()) {
        borderCount += vertex.position.z >= 0.2F && vertex.position.z < 0.27F;
        interiorCount += vertex.position.z >= 0.6F;
    }
    // Both bands have known spherical area, proportional to their width in z.
    if (static_cast<double>(borderCount) * (0.4 / 0.07) > static_cast<double>(interiorCount) * 1.3) {
        throw std::runtime_error("Refinement produced a dense border: " +
                                 std::to_string(borderCount) + " border vs " +
                                 std::to_string(interiorCount) + " interior points.");
    }
    std::size_t borderInserted = 0;
    std::size_t interiorInserted = 0;
    for (std::size_t i = coarse->GetVertices().size(); i < refined->GetVertices().size(); ++i) {
        const auto z = refined->GetVertices()[i].position.z;
        borderInserted += z >= 0.2F && z < 0.27F;
        interiorInserted += z >= 0.6F;
    }
    if (static_cast<double>(borderInserted) * (0.4 / 0.07) > static_cast<double>(interiorInserted) * 1.3) {
        throw std::runtime_error("Refinement concentrated insertions at the border: " +
                                 std::to_string(borderInserted) + " border vs " +
                                 std::to_string(interiorInserted) + " interior points.");
    }
    for (std::size_t i = coarse->GetVertices().size(); i < refined->GetVertices().size(); ++i) {
        check(refined->GetVertices()[i].selectionWeight >= 0.5F,
              "Refinement inserted points outside the selected region.");
    }
    const auto restored = refined->CoarsenSelectedRegion();
    check(restored != nullptr && restored->GetVertices().size() == coarse->GetVertices().size(),
          "Coarsening did not reverse refinement of the coarsened region.");
    verifyTopology(*restored);
    for (std::size_t i = 0; i < coarse->GetVertices().size(); ++i) {
        check(restored->GetVertices()[i].position == coarse->GetVertices()[i].position &&
              restored->GetVertices()[i].elevation == coarse->GetVertices()[i].elevation &&
              restored->GetVertices()[i].selectionWeight == coarse->GetVertices()[i].selectionWeight,
              "Refinement and coarsening changed an existing coarse site.");
    }
}

// Coefficient of variation of all edge lengths; lower means more uniform cells.
double edgeLengthSpread(const SphericalGridSnapshot& snapshot) {
    const auto& vertices = snapshot.GetVertices();
    const auto& edges = snapshot.GetHalfEdges();
    std::vector<double> lengths;
    lengths.reserve(edges.size());
    for (const auto& edge : edges) {
        const auto& from = vertices[static_cast<std::size_t>(edge.originVertex)];
        const auto& to = vertices[static_cast<std::size_t>(edges[edge.nextEdge].originVertex)];
        lengths.push_back(glm::length(glm::dvec3(from.position) - glm::dvec3(to.position)));
    }
    double mean = 0.0;
    for (const auto value : lengths) {
        mean += value;
    }
    mean /= lengths.size();
    double variance = 0.0;
    for (const auto value : lengths) {
        variance += (value - mean) * (value - mean);
    }
    return std::sqrt(variance / lengths.size()) / mean;
}

void verifyRelaxation() {
    GridOptions plain{2000, 0.0, 7};
    GridOptions relaxed = plain;
    relaxed.relaxationIterations = 5;
    SphericalGrid first(plain);
    SphericalGrid second(relaxed);
    SphericalGrid repeat(relaxed);
    verifyTopology(*second.GetSnapshot());
    for (const auto& vertex : second.GetSnapshot()->GetVertices()) {
        check(std::abs(glm::length(glm::dvec3(vertex.position)) - 1.0) < 1e-6,
              "Relaxed vertex is not on the unit sphere.");
    }
    check(edgeLengthSpread(*second.GetSnapshot()) < edgeLengthSpread(*first.GetSnapshot()),
          "Lloyd relaxation did not make the point spacing more uniform.");
    for (std::size_t i = 0; i < 2000; ++i) {
        check(second.GetSnapshot()->GetVertices()[i].position ==
                  repeat.GetSnapshot()->GetVertices()[i].position,
              "Relaxed generation is not reproducible.");
    }
    relaxed.relaxationIterations = 101;
    expectInvalid([&] { SphericalGrid invalid(relaxed); });
    relaxed.relaxationIterations = 3;
    relaxed.poissonVariability = 0.5;
    SphericalGrid variableSpacing(relaxed);
    verifyTopology(*variableSpacing.GetSnapshot());
}

void verifyCancellation() {
    GridGenerationControl progress;
    GridOptions options{2000, 0.1, 3};
    options.relaxationIterations = 2;
    const SphericalGridSnapshot completed(options, &progress);
    check(progress.GetProgress() == 1.0F, "Completed generation did not report full progress.");
    check(completed.GetVertices().size() == 2000, "Generation with a control produced a wrong grid.");

    GridGenerationControl cancelled;
    cancelled.Cancel();
    bool threw = false;
    try {
        const SphericalGridSnapshot snapshot(options, &cancelled);
    } catch (const GridGenerationCancelled&) {
        threw = true;
    }
    check(threw, "Cancelled generation did not throw.");

    GridGenerationControl gridProgress;
    SphericalGrid controlledGrid(options, &gridProgress);
    check(gridProgress.GetProgress() == 1.0F &&
              controlledGrid.GetSnapshot()->GetVertices().size() == options.pointCount &&
              controlledGrid.GetElevationLayer().GetValues().size() == options.pointCount,
          "Controlled grid construction did not finish with its initialized layer.");
    threw = false;
    try {
        SphericalGrid cancelledGrid(options, &cancelled);
    } catch (const GridGenerationCancelled&) {
        threw = true;
    }
    check(threw, "Cancelled grid construction did not throw.");

    SphericalGrid grid({1000, 0.0, 1});
    const auto before = grid.GetSnapshot();
    check(grid.GetSnapshot() == before, "Snapshot changed unexpectedly.");
    auto replacement = std::make_shared<const SphericalGridSnapshot>(options);
    grid.InstallSnapshot(replacement);
    check(grid.GetSnapshot() == replacement, "Installed snapshot was not published.");
    expectInvalid([&] { grid.InstallSnapshot(nullptr); });
}

void verifyPlanetRadius() {
    SphericalGrid grid({1000, 0.0, 18});
    std::vector<float> elevations(1000, 123.0F);
    grid.SetElevations(elevations);
    grid.SetSelectionWeights(std::vector<float>(1000, 0.5F));
    const auto before = grid.GetSnapshot();
    grid.SetPlanetRadius(3000.0);
    const auto after = grid.GetSnapshot();
    check(after->GetOptions().planetRadius == 3000.0 &&
          before->GetOptions().planetRadius == 6371.0 &&
          after->GetTriangleIndices() == before->GetTriangleIndices() &&
          after->HasSelection(),
          "Changing planet radius mutated old snapshots or changed topology/selection.");
    for (std::size_t i = 0; i < elevations.size(); ++i) {
        check(after->GetVertices()[i].position == before->GetVertices()[i].position &&
              after->GetVertices()[i].elevation == 123.0F &&
              after->GetVertices()[i].selectionWeight == 0.5F &&
              grid.GetElevationLayer().GetValues()[i] == 123.0F,
              "Changing planet radius changed vertices or layer data.");
    }
    const glm::dvec3 center(after->GetVertices()[0].position);
    check(after->FindWithinRadius(center, 1500.0) == after->FindWithinRadius(center, 1500.0, 3000.0) &&
          after->FindWithinRadius(center, 1500.0).size() > before->FindWithinRadius(center, 1500.0).size(),
          "Default radius searches ignored planet geometry.");
    for (const double invalid : {0.0, -1.0, std::numeric_limits<double>::quiet_NaN(),
                                 std::numeric_limits<double>::infinity()}) {
        expectInvalid([&] { grid.SetPlanetRadius(invalid); });
        check(grid.GetSnapshot() == after, "Invalid planet radius changed the model.");
        GridOptions options{1000, 0.0, 18};
        options.planetRadius = invalid;
        expectInvalid([&] { SphericalGrid invalidGrid(options); });
    }
    grid.SetElevations(elevations);
    check(grid.GetSnapshot()->GetOptions().planetRadius == 3000.0,
          "Elevation edits discarded the configured radius.");
}

void verifyLayerElevationEdits() {
    SphericalGrid grid({1000, 0.0, 19});
    auto& original = grid.GetElevationLayer();
    grid.AddElevationLayer("Other", "default.map", "grayscale.map");
    grid.SetActiveLayer("Other");
    const auto snapshot = grid.GetSnapshot();
    const std::vector<float> elevations(1000, 123.0F);
    grid.SetElevations(original, elevations);
    check(grid.GetSnapshot() == snapshot && original.GetValues()[0] == 123.0F &&
          grid.GetElevationLayer().GetValues()[0] == 0.0F &&
          grid.GetActiveLayer().GetName() == "Other",
          "Editing an inactive layer changed the active layer or its snapshot.");
    expectInvalid([&] { grid.SetElevations(original, std::span(elevations).first(1)); });
    ElevationLayer foreign;
    expectInvalid([&] { grid.SetElevations(foreign, elevations); });
    check(grid.GetSnapshot() == snapshot && original.GetValues()[0] == 123.0F,
          "Invalid layer edits changed the grid.");
    grid.SetActiveLayer("Elevation");
    check(grid.GetSnapshot()->GetVertices()[0].elevation == 123.0F,
          "Activating an edited layer did not publish its elevations.");
}

void verifyDensityResampling() {
    SphericalGrid grid({1300, 0.3, 18});
    const auto plane = [](glm::dvec3 p) { return 1000.0 + glm::dot(p, glm::dvec3(500, 300, -400)); };
    const auto mask = [](glm::dvec3 p) { return 0.5 + 0.4 * p.z; };
    std::vector<float> elevations;
    std::vector<float> selection;
    for (const auto& vertex : grid.GetSnapshot()->GetVertices()) {
        elevations.push_back(static_cast<float>(plane(glm::dvec3(vertex.position))));
        selection.push_back(static_cast<float>(mask(glm::dvec3(vertex.position))));
    }
    grid.SetElevations(elevations);
    auto& other = grid.AddElevationLayer("Other", "default.map", "grayscale.map");
    grid.SetActiveLayer("Other");
    for (auto& value : elevations) {
        value *= -3.0F;
    }
    grid.SetElevations(elevations);
    other.SetValidity(std::vector<std::uint8_t>(elevations.size(), 1));
    other.SetBlendMode(LayerBlendMode::Add);
    grid.SetLayerVisible("Other", false);
    grid.SetActiveLayer("Elevation");
    grid.SetSelectionWeights(selection);

    // Test both directions. Each reference hit comes from an independent
    // ray/plane intersection and triangle-side test.
    for (const auto count : {1000U, 1700U}) {
        const auto before = grid.GetSnapshot();
        GridOptions options{count, 0.5, 23};
        options.planetRadius = 3000.0;
        auto prepared = grid.PrepareResampledGrid(options);
        check(grid.GetSnapshot() == before && other.GetValueCount() == before->GetVertices().size(),
              "Preparing a density change modified the old grid.");
        grid.InstallResampledGrid(std::move(prepared));
        const auto after = grid.GetSnapshot();
        check(after->GetVertices().size() == count && after->GetOptions().planetRadius == 3000.0 &&
              after->HasSelection() && grid.GetActiveLayer().GetName() == "Elevation" &&
              other.GetValueCount() == count && !other.IsVisible() &&
              other.GetBlendMode() == LayerBlendMode::Add,
              "Density change did not preserve layer metadata, active layer or selection.");
        const auto& indices = before->GetTriangleIndices();
        const auto& vertices = before->GetVertices();
        for (std::size_t i = 0; i < count; ++i) {
            const auto& vertex = after->GetVertices()[i];
            check(grid.GetElevationLayer().GetValues()[i] == vertex.elevation &&
                  std::abs(other.GetValues()[i] + 3.0F * vertex.elevation) < 0.001F,
                  "Inactive layer did not receive the same linear interpolation.");
            if (count != 1000 || i % 10 != 0) {
                continue;
            }
            const glm::dvec3 q(vertex.position);
            bool hitFace = false;
            for (std::size_t t = 0; t < indices.size(); t += 3) {
                const glm::dvec3 a(vertices[indices[t]].position);
                const glm::dvec3 b(vertices[indices[t + 1]].position);
                const glm::dvec3 c(vertices[indices[t + 2]].position);
                const auto n = glm::cross(b - a, c - a);
                if (glm::dot(n, q) <= 0.0) {
                    continue;
                }
                const auto p = q * (glm::dot(n, a) / glm::dot(n, q));
                if (glm::dot(n, glm::cross(b - a, p - a)) < 0.0 ||
                    glm::dot(n, glm::cross(c - b, p - b)) < 0.0 ||
                    glm::dot(n, glm::cross(a - c, p - c)) < 0.0) {
                    continue;
                }
                check(std::abs(vertex.elevation - plane(p)) < 0.0002 &&
                      std::abs(vertex.selectionWeight - mask(p)) < 0.000001,
                      "Resampled elevation or selection does not match the affine face data.");
                hitFace = true;
                break;
            }
            check(hitFace, "Reference ray did not hit an old face.");
        }
    }
}

double meanIncidentEdgeLength(const SphericalGridSnapshot& snapshot, auto inBand) {
    const auto& vertices = snapshot.GetVertices();
    const auto& edges = snapshot.GetHalfEdges();
    double sum = 0.0;
    std::size_t count = 0;
    for (const auto& edge : edges) {
        const auto& a = vertices[static_cast<std::size_t>(edge.originVertex)];
        const auto& b = vertices[static_cast<std::size_t>(edges[static_cast<std::size_t>(
            edge.nextEdge)].originVertex)];
        if (inBand(a.position) && inBand(b.position)) {
            sum += glm::length(a.position - b.position);
            ++count;
        }
    }
    check(count > 0, "No edges in the measured band.");
    return sum / static_cast<double>(count);
}

void verifyOptimisation() {
    SphericalGrid grid({6000, 0.0, 77, 8});
    std::vector<float> elevations;
    for (const auto& vertex : grid.GetSnapshot()->GetVertices()) {
        const auto& p = vertex.position;
        elevations.push_back(p.z > 0.4F ? 2000.0F * std::sin(25.0F * p.x) * std::sin(25.0F * p.y)
                                        : 0.0F);
    }
    grid.SetElevations(elevations);
    const auto original = grid.GetSnapshot();
    expectInvalid([&] { original->OptimiseDensity(0.5F); });
    expectInvalid([&] { original->OptimiseDensity(std::nanf("")); });

    const auto optimised = original->OptimiseDensity(4.0F);
    check(optimised != nullptr, "Optimisation returned no grid for varied terrain.");
    verifyTopology(*optimised);
    const double countRatio = static_cast<double>(optimised->GetVertices().size()) /
                              static_cast<double>(original->GetVertices().size());
    check(countRatio > 0.97 && countRatio < 1.03, "Optimisation changed the point count too much.");
    const auto busy = [](const glm::vec3& p) { return p.z > 0.6F; };
    const auto quiet = [](const glm::vec3& p) { return p.z < 0.0F; };
    const double before = meanIncidentEdgeLength(*original, quiet) /
                          meanIncidentEdgeLength(*original, busy);
    const double after = meanIncidentEdgeLength(*optimised, quiet) /
                         meanIncidentEdgeLength(*optimised, busy);
    check(before < 1.3 && after > 2.0 && after < 6.0,
          "Optimisation did not produce the requested spacing contrast.");
    for (const auto& vertex : optimised->GetVertices()) {
        check(std::isfinite(vertex.elevation) && vertex.selectionWeight == 0.0F,
              "Optimisation produced invalid attributes.");
    }

    const auto verifyMaskedMeshDecisions = [] {
        SphericalGrid grid({1000, 0.0, 191, 1});
        const auto initial = grid.GetSnapshot();
        const auto count = initial->GetVertices().size();
        std::vector<std::uint8_t> validity(count);
        std::vector<float> first(count), second(count);
        for (std::size_t i = 0; i < count; ++i) {
            validity[i] = initial->GetVertices()[i].position.x > -0.3F;
            const auto p = initial->GetVertices()[i].position;
            first[i] = validity[i] ? 1500.0F + 700.0F * std::sin(12.0F * p.z) : -30000.0F;
            second[i] = validity[i] ? first[i] : 30000.0F;
        }
        grid.SetElevations(first);
        grid.SetSelectionWeights(std::vector<float>(count, 1.0F));
        const auto a = grid.GetSnapshot();
        grid.SetElevations(second);
        const auto b = grid.GetSnapshot();
        const auto optimiseA = a->OptimiseDensity(3.0F, nullptr, validity);
        const auto optimiseB = b->OptimiseDensity(3.0F, nullptr, validity);
        check(optimiseA && optimiseB &&
              optimiseA->GetVertices().size() == optimiseB->GetVertices().size(),
              "Masked optimisation failed or changed point count with placeholders.");
        for (std::size_t i = 0; i < optimiseA->GetVertices().size(); ++i) {
            const auto& left = optimiseA->GetVertices()[i];
            const auto& right = optimiseB->GetVertices()[i];
            check(left.position == right.position,
                  "No-data placeholder affected optimisation geometry.");
            const auto nearest = a->FindNearest(glm::dvec3(left.position));
            if (a->GetVertices()[nearest].position != left.position) {
                check(left.elevation == right.elevation,
                      "No-data placeholder affected optimised elevations.");
            }
        }
        const auto coarseA = a->CoarsenSelectedRegion(100.0F, 30, validity);
        const auto coarseB = b->CoarsenSelectedRegion(100.0F, 30, validity);
        check(static_cast<bool>(coarseA) == static_cast<bool>(coarseB),
              "No-data placeholders affected coarsening eligibility.");
        if (coarseA) {
            check(coarseA->GetVertices().size() == coarseB->GetVertices().size(),
                  "No-data placeholders changed coarsening point count.");
            for (std::size_t i = 0; i < coarseA->GetVertices().size(); ++i) {
                const auto& left = coarseA->GetVertices()[i];
                const auto& right = coarseB->GetVertices()[i];
                check(left.position == right.position,
                      "No-data placeholders changed coarsening geometry.");
                const auto nearest = a->FindNearest(glm::dvec3(left.position));
                if (a->GetVertices()[nearest].position != left.position) {
                    check(left.elevation == right.elevation,
                          "No-data placeholder affected coarsened elevations.");
                }
            }
        }
        std::vector<std::uint8_t> none(count, 0);
        check(!a->OptimiseDensity(3.0F, nullptr, none),
              "Optimisation should not infer terrain variation from no-data values.");
        expectInvalid([&] { a->OptimiseDensity(3.0F, nullptr, std::span(validity).first(1)); });
        expectInvalid([&] { a->CoarsenSelectedRegion(1.0F, 0, std::span(validity).first(1)); });
    };
    verifyMaskedMeshDecisions();

    GridGenerationControl progress;
    check(original->OptimiseDensity(4.0F, &progress) != nullptr &&
          progress.GetProgress() >= 0.9F, "Optimisation did not report progress.");
    GridGenerationControl cancelled;
    cancelled.Cancel();
    bool wasCancelled = false;
    try {
        original->OptimiseDensity(4.0F, &cancelled);
    } catch (const GridGenerationCancelled&) {
        wasCancelled = true;
    }
    check(wasCancelled, "Optimisation ignored cancellation.");

    const auto uniformRatio = original->OptimiseDensity(1.0F);
    check(uniformRatio != nullptr, "Unit ratio optimisation failed.");
    verifyTopology(*uniformRatio);

    SphericalGrid flat({2000, 0.0, 5});
    check(flat.GetSnapshot()->OptimiseDensity(4.0F) == nullptr,
          "Flat terrain should have nothing to optimise.");

    std::vector<float> selection;
    for (const auto& vertex : original->GetVertices()) {
        selection.push_back(vertex.position.y > 0.0F ? 1.0F : 0.0F);
    }
    grid.SetSelectionWeights(selection, true);
    const auto selected = grid.GetSnapshot();
    const auto regional = selected->OptimiseDensity(4.0F);
    check(regional != nullptr, "Regional optimisation failed.");
    verifyTopology(*regional);
    check(regional->HasSelection() && regional->GetVertices().size() > 5800 &&
          regional->GetVertices().size() < 6200, "Regional optimisation changed the point count.");
    std::size_t preserved = 0;
    std::size_t unselected = 0;
    std::unordered_set<std::uint64_t> kept;
    const auto key = [](const glm::vec3& p) {
        return std::hash<float>{}(p.x) ^ (std::hash<float>{}(p.y) << 1) ^
               (std::hash<float>{}(p.z) << 2);
    };
    for (const auto& vertex : regional->GetVertices()) {
        kept.insert(key(vertex.position));
    }
    for (const auto& vertex : selected->GetVertices()) {
        if (vertex.selectionWeight < 0.5F) {
            ++unselected;
            preserved += kept.contains(key(vertex.position)) ? 1U : 0U;
        }
    }
    check(unselected > 0 && preserved == unselected,
          "Regional optimisation moved points outside the selection.");
}

void verifyAstronomicalParameters() {
    SphericalGrid grid({1000, 0.0, 18});
    grid.SetPlanetParameters(6371.0, 149597870.7, 1.016710, 23.4392811);
    const auto before = grid.GetSnapshot();

    grid.SetPlanetParameters(6000.0, 1'000'000'000.0, 1.5, 30.0);
    const auto after = grid.GetSnapshot();
    check(after != before &&
          after->GetOptions().planetRadius == 6000.0 &&
          after->GetOptions().semiMajorAxis == 1'000'000'000.0 &&
          after->GetOptions().eccentricityRatio == 1.5 &&
          after->GetOptions().obliquityDegrees == 30.0,
          "Astronomical planet parameters did not update atomically.");

    expectInvalid([&] { grid.SetPlanetParameters(0.0, 1.0, 1.0, 23.0); });
    expectInvalid([&] { grid.SetPlanetParameters(6000.0, 0.0, 1.0, 23.0); });
    expectInvalid([&] { grid.SetPlanetParameters(6000.0, 1.0, 0.5, 23.0); });
    expectInvalid([&] { grid.SetPlanetParameters(6000.0, 1.0, 1.0, -1.0); });
    expectInvalid([&] { grid.SetPlanetParameters(6000.0, 1.0, 1.0, 91.0); });
    check(grid.GetSnapshot() == after, "Invalid astronomical parameters changed the model.");
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--scale") {
            const auto start = std::chrono::steady_clock::now();
            SphericalGrid grid({1'000'000, 0.5, 42});
            const auto snapshot = grid.GetSnapshot();
            verifyGeometry(*snapshot);
            verifyTopology(*snapshot);
            check(snapshot->FindNearest(glm::dvec3(snapshot->GetVertices()[12345].position)) == 12345,
                  "Million-point nearest query failed.");
            std::cout << "Million-point generation and validation: "
                      << std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count()
                      << " seconds.\n";
        } else {
            for (const auto variability : {0.0, 0.15, 1.0}) {
                SphericalGrid grid({1000, variability, 42});
                const auto snapshot = grid.GetSnapshot();
                verifyGeometry(*snapshot);
                verifyTopology(*snapshot);
                verifyQueries(*snapshot);
            }
            verifyValidationAndRegeneration();
            verifyAdaptiveRefinementAndCoarsening();
            verifyCoarsenThenRefineDensity();
            verifyRelaxation();
            verifyCancellation();
            verifyPlanetRadius();
            verifyLayerElevationEdits();
            verifyDensityResampling();
            verifyOptimisation();
            verifyAstronomicalParameters();
        }
        std::cout << "Spherical grid tests passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Spherical grid test failed: " << error.what() << '\n';
        return 1;
    }
}
