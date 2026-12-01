// SPDX-License-Identifier: MIT
#pragma once

// How many columns the overview's cards take.
//
// cards: the cards shown. widthFit: how many columns of cards fit the
// width at their minimum (at least 1). preferred: the most columns
// taken while everything fits the height. rowsFit: how many rows fit the
// height without scrolling.
//
// Up to preferred columns, as many as fit the width; then as few as give
// the same number of rows, so 4 cards take 2 + 2 rather than 3 + 1. Where
// the rows don't fit the height, one more column at a time while the
// width allows it and it saves a row.
int gridColumns(int cards, int widthFit, int preferred, int rowsFit);
