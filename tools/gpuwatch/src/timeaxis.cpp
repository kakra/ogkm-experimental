// SPDX-License-Identifier: MIT
#include "timeaxis.h"

#include <algorithm>
#include <cmath>

double TimeAxis::xOf(double age) const
{
    if (age <= 0.0)
        return 1.0;
    if (age >= span)
        return 0.0;
    return 1.0 - std::log1p(age / tau) / std::log1p(span / tau);
}

double TimeAxis::ageOf(double x) const
{
    if (x >= 1.0)
        return 0.0;
    if (x <= 0.0)
        return span;
    return tau * std::expm1((1.0 - x) * std::log1p(span / tau));
}

std::vector<double> TimeAxis::gridAges() const
{
    std::vector<double> ages;
    for (double a = 10; a < 60 && a <= span; a += 10)
        ages.push_back(a);
    for (double a = 60; a < 600 && a <= span; a += 60)
        ages.push_back(a);
    for (double a = 600; a <= span; a += 300)
        ages.push_back(a);
    return ages;
}

bool TimeAxis::isMajor(double age)
{
    static constexpr double kMajor[] = {10, 60, 600, 900, 3600};
    return std::any_of(std::begin(kMajor), std::end(kMajor),
                       [age](double m) { return std::abs(age - m) < 1e-6; });
}

std::vector<double> placeTickLabels(const std::vector<TickLabel> &labels, double width,
                                    double gap)
{
    std::vector<double> left(labels.size(), NAN);
    for (size_t i = 0; i < labels.size(); ++i) {
        const double w = labels[i].width;
        const double x = std::clamp(labels[i].center - w / 2, 0.0, std::max(0.0, width - w));
        bool free = true;
        for (size_t j = 0; j < i && free; ++j) {
            if (!std::isnan(left[j]) && x < left[j] + labels[j].width + gap && x + w + gap > left[j])
                free = false;
        }
        if (free)
            left[i] = x;
    }
    return left;
}
