// Standard C++ includes
#include <array>
#include <stdexcept>

// ROOT includes

// Project includes
#include "CACrosstalkCorrection.hpp"
#include "CAUtilities.hpp"
#include "TCAHit.hpp"

std::vector<std::pair<std::string, CACrosstalkCorrection::Matrix>>
    CACrosstalkCorrection::LoadMatrices(const std::string& fileName)
{
    std::vector<std::pair<std::string, Matrix>> matrices;

    for (const auto& [section, rows] : CAUtilities::ReadSectionedFile(fileName))
    {
        const size_t n = rows.size();
        if (n == 0) continue;
        if (n > kMaxSegments)
            throw std::runtime_error("[ERROR] Crosstalk matrix \"" + section + "\" in " + fileName + " has more than " +
                                     std::to_string(kMaxSegments) + " rows");

        Matrix matrix(n, std::vector<double>(n, 0.0));
        for (const auto& row : rows)
        {
            // row = segment a_i0 a_i1 ... a_i(n-1)
            if (row.size() != n + 1)
                throw std::runtime_error("[ERROR] Crosstalk matrix \"" + section + "\" in " + fileName + ": expected " +
                                         std::to_string(n + 1) + " columns (segment + " + std::to_string(n) +
                                         " coefficients)");
            const size_t i = static_cast<size_t>(row[0]);
            if (i >= n)
                throw std::runtime_error("[ERROR] Crosstalk matrix \"" + section + "\" in " + fileName +
                                         ": segment index " + std::to_string(i) + " out of range");
            for (size_t j = 0; j < n; j++) matrix[i][j] = row[j + 1];
        }
        matrices.emplace_back(section, std::move(matrix));
    }
    return matrices;
}

TCADetector::HitCorrection CACrosstalkCorrection::MakeHitCorrection(const Matrix& matrix)
{
    return [matrix](std::vector<TCAChannelHit>& hits) {
        if (hits.size() < 2 || hits.size() > kMaxSegments) return; // Nothing to correct for a single hit

        // Compute every correction from the *measured* energies first, then apply them (as in CASort)
        std::array<double, kMaxSegments> correction{};
        for (size_t a = 0; a < hits.size(); a++)
        {
            const size_t i = static_cast<size_t>(hits[a].fIndex);
            if (i >= matrix.size()) continue;
            for (size_t b = 0; b < hits.size(); b++)
            {
                const size_t j = static_cast<size_t>(hits[b].fIndex);
                if (a == b || j >= matrix.size() || !(hits[b].fEnergy > 0)) continue;
                correction[a] += matrix[i][j] * hits[b].fEnergy;
            }
        }
        for (size_t a = 0; a < hits.size(); a++) hits[a].fEnergy -= correction[a];
    };
}
