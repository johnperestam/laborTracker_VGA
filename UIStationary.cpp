#include "UIStationary.h"
 // for cursor(), terminal.write(), etc.

// =========================
// Orders Column Layout
// =========================
const int ORDER_SEPARATORS[4] = {8, 39, 55, 70};
const int ORDER_COL_START[5]  = {1, 9, 40, 56, 71};

// =========================
// Orders Headers
// =========================
const char ORDER_HEADER[] =
  "ORDER #\xB3"
  "         CUSTOMER NAME        \xB3"
  "       PO      \xB3"
  "   SALES REP  \xB3"
  " DATE DUE ";

const char ORDER_HLINE[] =
  "\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC5"
  "\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC5"
  "\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC5"
  "\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC5"
  "\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4";

// =========================
// Lines Column Layout
// =========================
const int LINE_SEPARATORS[5] = {5, 10, 16, 58, 69};
const int LINE_COL_START[6]  = {1, 6, 11, 17, 59, 70};

// =========================
// Lines Headers
// =========================
const char LINES_HEADER[] =
  "LN# \xB3"
  "QTY \xB3"
  " UOM \xB3"
  "               DESCRIPTION               \xB3"
  "  WIDTH   \xB3"
  "  LENGTH  ";

const char LINES_HLINE[] =
  "\xC4\xC4\xC4\xC4\xC5"
  "\xC4\xC4\xC4\xC4\xC5"
  "\xC4\xC4\xC4\xC4\xC4\xC5"
  "\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC5"
  "\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC5"
  "\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4";

// =========================
// Utility Functions
// =========================
void drawFullHeightSeparator(int col,int SCREEN) {
    if (SCREEN = 0) {
        for (int r = 4; r <= 33; r++) {
            cursorHelper(r, col);
            terminal.write((char)179);
        }
    }
    if (SCREEN = 1){
        for (int r = 5; r <= 33; r++) {
            cursorHelper(r, col);
            terminal.write((char)179);
        }
    }
}

void printColumnSafe(int row, int colIndex,
                     const int *colStart, int colCount,
                     const int *colSeps,  int sepCount,
                     const String &text)
{
    int startX = colStart[colIndex];
    int endX;

    // if this is NOT the last column → use separator
    if (colIndex < sepCount)
        endX = colSeps[colIndex];
    else
        endX = 81;   // full screen width + 1 (FabGL is 1–80)

    int width = endX - startX;

    cursorHelper(row, startX);

    for (int i = 0; i < width; i++) {
        char c = text[i];
        //terminal.write(c ? c : ' ');
        terminal.write(c);
    }
}

void printCharArray(const char* arr) {
  // Print each character one by one
  for (int i = 0; arr[i] != '\0'; i++) {
    terminal.write(arr[i]);
  }
  terminal.write('\n'); // newline at the end
}

// =========================
// STATIC ORDERS SCREEN
// =========================
void drawOrdersStaticFrame() {
    int SCREEN=0;
    terminal.write("\e[2J\e[H");

    // Top bar
    cursorHelper(1, 1);
    terminal.write("\e[30;47m                                  SELECT ORDER                                  \e[0m");

    // Headers
    printCharArray(ORDER_HEADER);
    printCharArray(ORDER_HLINE);

    // Vertical separators
    for (int i = 0; i < 4; i++) drawFullHeightSeparator(ORDER_SEPARATORS[i],SCREEN);

    // Bottom border
    cursorHelper(34, 1);
    for (int i = 0; i < 80; i++) terminal.write((char)219);
}

// =========================
// STATIC LINES SCREEN
// =========================
void drawLinesStaticFrame() {
    int SCREEN=1;
    terminal.write("\e[2J\e[H");

    // Top bar (order info area is dynamic)

    // Title bar
    cursorHelper(2, 1);
    terminal.write("\e[7m                                   SELECT LINE                                  \e[0m");

    // Headers
    printCharArray(LINES_HEADER);
    cursorHelper(4,1);
    printCharArray(LINES_HLINE);

   // Full-height separators
    for (int i = 0; i < 5; i++) drawFullHeightSeparator(LINE_SEPARATORS[i],SCREEN);

    // Bottom thick line
    cursorHelper(34, 1);
    for (int i = 0; i < 80; i++) terminal.write((char)219);

}
