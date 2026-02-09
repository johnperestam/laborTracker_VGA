#pragma once
#include <Arduino.h>
#include "fabgl.h"

extern fabgl::Terminal terminal;

inline void cursorHelper(int row, int col) { terminal.printf("\e[%d;%dH", row, col); }


// =========================
// Orders
// =========================
void drawOrdersStaticFrame();
extern const int ORDER_SEPARATORS[4];
extern const int ORDER_COL_START[5];
extern const char ORDER_HEADER[];
extern const char ORDER_HLINE[];

// =========================
// Lines
// =========================
void drawLinesStaticFrame();
extern const int LINE_SEPARATORS[5];
extern const int LINE_COL_START[6];
extern const char LINES_HEADER[];
extern const char LINES_HLINE[];

// =========================
// Shared Utilities
// =========================
void drawFullHeightSeparator(int col,int SCREEN);
void printColumnSafe(int row, int colIndex, const int *colStart, int colCount, const int *colSeps, int sepCount,const String &text);
void printCharArray(const char* arr);
