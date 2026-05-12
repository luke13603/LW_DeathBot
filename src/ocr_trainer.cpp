#include <iostream>
#include <string>
#include <fstream>
#include <chrono>
#include <opencv2/opencv.hpp>
#include <opencv2/highgui.hpp>

#define ADB "C:\\adb\\platform-tools\\adb.exe"

// -------------------------------------------------------
// OCR Region Trainer
// Tune x, y, w, h and binarization threshold with sliders.
// Press:
//   [R] = refresh screenshot from device
//   [O] = run OCR on current crop and print result
//   [L] = live mode — auto OCR every second
//   [S] = save ocr_input.png for inspection
//   [I] = invert threshold (white text on dark bg)
//   [P] = cycle --psm mode (7, 8, 13)
//   [Q] = quit and print final coords
// -------------------------------------------------------

cv::Mat g_screen;
int g_x         = 110;
int g_y         = 400;
int g_w         = 150;
int g_h         = 40;
int g_binThresh = 150;
int g_scale     = 300;
int g_invert    = 1;
bool g_liveMode = false;

std::string g_lastOcrResult = "";
std::string g_lastParsed    = "";

const int PSM_MODES[] = { 7, 8, 13 };
int g_psmIndex = 0;

// -------------------------------------------------------
// Parse time string to seconds for display
// -------------------------------------------------------
std::string parseForDisplay(const std::string& text) {
    std::string cleaned;
    for (char c : text)
        if (isdigit(c) || c == ':') cleaned += c;

    if (cleaned.size() == 8 && cleaned[2] == ':' && cleaned[5] == ':') {
        int h = std::stoi(cleaned.substr(0, 2));
        int m = std::stoi(cleaned.substr(3, 2));
        int s = std::stoi(cleaned.substr(6, 2));
        int total = h * 3600 + m * 60 + s;
        char buf[64];
        snprintf(buf, sizeof(buf), "%s -> %ds", cleaned.c_str(), total);
        return buf;
    }
    if (cleaned.size() == 5 && cleaned[2] == ':') {
        int m = std::stoi(cleaned.substr(0, 2));
        int s = std::stoi(cleaned.substr(3, 2));
        int total = m * 60 + s;
        char buf[64];
        snprintf(buf, sizeof(buf), "%s -> %ds", cleaned.c_str(), total);
        return buf;
    }
    return cleaned.empty() ? "NO MATCH" : cleaned;
}

// -------------------------------------------------------
// Run OCR and return raw text
// -------------------------------------------------------
std::string runOCRInternal(int x, int y, int w, int h) {
    if (g_screen.empty()) return "";

    x = std::max(0, std::min(x, g_screen.cols - 2));
    y = std::max(0, std::min(y, g_screen.rows - 2));
    w = std::max(1, std::min(w, g_screen.cols - x));
    h = std::max(1, std::min(h, g_screen.rows - y));

    cv::Mat cropped = g_screen(cv::Rect(x, y, w, h)).clone();

    cv::Mat upscaled, gray, blurred, thresh;
    double sc = g_scale / 100.0;
    cv::resize(cropped, upscaled, cv::Size(), sc, sc, cv::INTER_CUBIC);
    cv::cvtColor(upscaled, gray, cv::COLOR_BGR2GRAY);
    cv::GaussianBlur(gray, blurred, cv::Size(3, 3), 0);

    int type = (g_invert == 0) ? cv::THRESH_BINARY : cv::THRESH_BINARY_INV;
    cv::threshold(blurred, thresh, g_binThresh, 255, type);
    cv::imwrite("ocr_input.png", thresh);

    char cmd[256];
    snprintf(cmd, sizeof(cmd),
        "C:\\Tesseract\\tesseract.exe ocr_input.png ocr_output --psm %d "
        "-c tessedit_char_whitelist=0123456789: quiet",
        PSM_MODES[g_psmIndex]);
    system(cmd);

    std::ifstream file("ocr_output.txt");
    if (!file.is_open()) return "";
    std::string text((std::istreambuf_iterator<char>(file)),
                      std::istreambuf_iterator<char>());
    file.close();
    return text;
}

// -------------------------------------------------------
// Redraw both windows
// -------------------------------------------------------
void redraw(int, void*) {
    if (g_screen.empty()) return;

    int x = std::max(0, std::min(g_x, g_screen.cols - 2));
    int y = std::max(0, std::min(g_y, g_screen.rows - 2));
    int w = std::max(1, std::min(g_w, g_screen.cols - x));
    int h = std::max(1, std::min(g_h, g_screen.rows - y));

    cv::Mat display = g_screen.clone();

    // Draw crop rectangle
    cv::rectangle(display, cv::Rect(x, y, w, h), cv::Scalar(0, 0, 255), 2);

    // Corner handles
    int cs = 10;
    cv::line(display, {x,     y    }, {x+cs,  y    }, cv::Scalar(0,255,255), 3);
    cv::line(display, {x,     y    }, {x,      y+cs }, cv::Scalar(0,255,255), 3);
    cv::line(display, {x+w,   y    }, {x+w-cs, y    }, cv::Scalar(0,255,255), 3);
    cv::line(display, {x+w,   y    }, {x+w,    y+cs }, cv::Scalar(0,255,255), 3);
    cv::line(display, {x,     y+h  }, {x+cs,   y+h  }, cv::Scalar(0,255,255), 3);
    cv::line(display, {x,     y+h  }, {x,      y+h-cs},cv::Scalar(0,255,255), 3);
    cv::line(display, {x+w,   y+h  }, {x+w-cs, y+h  }, cv::Scalar(0,255,255), 3);
    cv::line(display, {x+w,   y+h  }, {x+w,    y+h-cs},cv::Scalar(0,255,255), 3);

    // HUD bar
    cv::rectangle(display, cv::Rect(0, 0, display.cols, 80),
        cv::Scalar(0, 0, 0), cv::FILLED);

    char buf1[256];
    snprintf(buf1, sizeof(buf1),
        "x=%d  y=%d  w=%d  h=%d  thresh=%d  scale=%d%%  invert=%d  psm=%d",
        x, y, w, h, g_binThresh, g_scale, g_invert, PSM_MODES[g_psmIndex]);
    cv::putText(display, buf1,
        cv::Point(10, 20), cv::FONT_HERSHEY_SIMPLEX, 0.52,
        cv::Scalar(255, 255, 255), 1);

    cv::putText(display, "[R]refresh [O]ocr [L]live [I]invert [P]psm [S]save [Q]quit",
        cv::Point(10, 42), cv::FONT_HERSHEY_SIMPLEX, 0.48,
        cv::Scalar(160, 160, 160), 1);

    // OCR result line — green=matched, red=no match
    bool matched = (!g_lastParsed.empty() && g_lastParsed != "NO MATCH");
    cv::Scalar resultColor = matched ? cv::Scalar(0, 255, 0) : cv::Scalar(0, 0, 255);
    std::string liveTag    = g_liveMode ? "  [LIVE ON]" : "";
    std::string resultStr  = "OCR: [" + g_lastOcrResult + "]   Parsed: " + g_lastParsed + liveTag;
    cv::putText(display, resultStr,
        cv::Point(10, 66), cv::FONT_HERSHEY_SIMPLEX, 0.58,
        resultColor, 1);

    // Floating result label above crop box
    if (matched) {
        int labelY = std::max(y - 10, 90);
        cv::rectangle(display,
            cv::Rect(x, labelY - 24, (int)g_lastParsed.size() * 14 + 10, 28),
            cv::Scalar(0, 0, 0), cv::FILLED);
        cv::putText(display, g_lastParsed,
            cv::Point(x + 4, labelY),
            cv::FONT_HERSHEY_SIMPLEX, 0.8, cv::Scalar(0, 255, 0), 2);
    }

    // Scale for display
    cv::Mat disp;
    double s = 900.0 / display.rows;
    cv::resize(display, disp, cv::Size(), s, s);
    cv::imshow("OCR Trainer - Full Screen", disp);

    // ---- Crop Preview window ----
    cv::Mat cropped = g_screen(cv::Rect(x, y, w, h)).clone();
    cv::Mat upscaled, gray, blurred, thresh;
    double sc = g_scale / 100.0;
    cv::resize(cropped, upscaled, cv::Size(), sc, sc, cv::INTER_CUBIC);
    cv::cvtColor(upscaled, gray, cv::COLOR_BGR2GRAY);
    cv::GaussianBlur(gray, blurred, cv::Size(3, 3), 0);
    int type = (g_invert == 0) ? cv::THRESH_BINARY : cv::THRESH_BINARY_INV;
    cv::threshold(blurred, thresh, g_binThresh, 255, type);

    // Convert to BGR so we can overlay colored text
    cv::Mat previewColor;
    cv::cvtColor(thresh, previewColor, cv::COLOR_GRAY2BGR);

    // Draw cleaned OCR text at bottom of preview
    std::string cleaned;
    for (char c : g_lastOcrResult)
        if (isdigit(c) || c == ':') cleaned += c;

    if (!cleaned.empty()) {
        int textY = std::max(previewColor.rows - 8, 20);
        cv::putText(previewColor, cleaned,
            cv::Point(5, textY),
            cv::FONT_HERSHEY_SIMPLEX, 0.9,
            matched ? cv::Scalar(0, 180, 0) : cv::Scalar(0, 0, 200), 2);
    }

    // Scale preview to be at least 200px tall
    cv::Mat preview;
    double prevScale = std::max(1.0, 200.0 / previewColor.rows);
    cv::resize(previewColor, preview, cv::Size(), prevScale, prevScale, cv::INTER_NEAREST);
    cv::imshow("OCR Trainer - Crop Preview", preview);
}

void runOCR() {
    int x = std::max(0, std::min(g_x, g_screen.cols - 2));
    int y = std::max(0, std::min(g_y, g_screen.rows - 2));
    int w = std::max(1, std::min(g_w, g_screen.cols - x));
    int h = std::max(1, std::min(g_h, g_screen.rows - y));

    g_lastOcrResult = runOCRInternal(x, y, w, h);
    g_lastParsed    = parseForDisplay(g_lastOcrResult);

    std::cout << "  Raw OCR : [" << g_lastOcrResult << "]\n";
    std::cout << "  Parsed  : " << g_lastParsed << "\n";
    std::cout << "  Coords  : x=" << x << " y=" << y
              << " w=" << w << " h=" << h
              << " binThresh=" << g_binThresh
              << " scale=" << g_scale
              << " psm=" << PSM_MODES[g_psmIndex] << "\n\n";

    redraw(0, nullptr);
}

void captureScreen() {
    std::cout << "[ADB] Capturing screen...\n";
    system(ADB " exec-out screencap -p > trainer_screen.png");
    g_screen = cv::imread("trainer_screen.png");
    if (g_screen.empty())
        std::cerr << "  [ERROR] Could not load screenshot\n";
    else
        std::cout << "  Screen: " << g_screen.cols << "x" << g_screen.rows << "\n";
}

int main() {
    captureScreen();
    if (g_screen.empty()) return 1;

    cv::namedWindow("OCR Trainer - Full Screen",  cv::WINDOW_AUTOSIZE);
    cv::namedWindow("OCR Trainer - Crop Preview", cv::WINDOW_AUTOSIZE);

    cv::createTrackbar("X",         "OCR Trainer - Full Screen", &g_x,         g_screen.cols, redraw);
    cv::createTrackbar("Y",         "OCR Trainer - Full Screen", &g_y,         g_screen.rows, redraw);
    cv::createTrackbar("W",         "OCR Trainer - Full Screen", &g_w,         g_screen.cols, redraw);
    cv::createTrackbar("H",         "OCR Trainer - Full Screen", &g_h,         g_screen.rows, redraw);
    cv::createTrackbar("BinThresh", "OCR Trainer - Full Screen", &g_binThresh, 255,           redraw);
    cv::createTrackbar("Scale %",   "OCR Trainer - Full Screen", &g_scale,     400,           redraw);
    cv::createTrackbar("Invert",    "OCR Trainer - Full Screen", &g_invert,    1,             redraw);

    cv::setTrackbarMin("Scale %", "OCR Trainer - Full Screen", 100);
    cv::setTrackbarPos("W",       "OCR Trainer - Full Screen", g_w);
    cv::setTrackbarPos("H",       "OCR Trainer - Full Screen", g_h);
    cv::setTrackbarPos("Invert",  "OCR Trainer - Full Screen", g_invert);

    redraw(0, nullptr);

    std::cout << "\n=== Controls ===\n";
    std::cout << "  Drag sliders to move/resize the red crop box\n";
    std::cout << "  [R] Refresh screenshot from device\n";
    std::cout << "  [O] Run OCR once and print result\n";
    std::cout << "  [L] Toggle live mode (auto OCR + refresh every ~1s)\n";
    std::cout << "  [I] Toggle invert (for white text on dark bg)\n";
    std::cout << "  [P] Cycle PSM mode: 7 -> 8 -> 13\n";
    std::cout << "  [S] Save ocr_input.png\n";
    std::cout << "  [Q] Quit and print final coords\n\n";

    auto lastLive = std::chrono::steady_clock::now();

    while (true) {
        int key = cv::waitKey(30) & 0xFF;

        if (key == 'q' || key == 'Q') {
            std::cout << "\n=== Final Coords (paste into ocrScreenTimer) ===\n";
            printf("  int x = %d, y = %d, w = %d, h = %d;\n", g_x, g_y, g_w, g_h);
            printf("  // binThresh=%d  scale=%.1f  psm=%d  invert=%d\n",
                g_binThresh, g_scale / 100.0, PSM_MODES[g_psmIndex], g_invert);
            break;
        }
        if (key == 'r' || key == 'R') { captureScreen(); redraw(0, nullptr); }
        if (key == 'o' || key == 'O') { runOCR(); }
        if (key == 's' || key == 'S') {
            cv::imwrite("saved_ocr_input.png", cv::imread("ocr_input.png"));
            std::cout << "[SAVE] saved_ocr_input.png\n";
        }
        if (key == 'i' || key == 'I') {
            g_invert = 1 - g_invert;
            cv::setTrackbarPos("Invert", "OCR Trainer - Full Screen", g_invert);
            redraw(0, nullptr);
        }
        if (key == 'p' || key == 'P') {
            g_psmIndex = (g_psmIndex + 1) % 3;
            std::cout << "  [PSM] Switched to --psm " << PSM_MODES[g_psmIndex] << "\n";
            redraw(0, nullptr);
        }
        if (key == 'l' || key == 'L') {
            g_liveMode = !g_liveMode;
            std::cout << "  [LIVE] " << (g_liveMode ? "ON - auto OCR every 1s" : "OFF") << "\n";
        }

        // Live mode — capture + OCR every 1 second
        if (g_liveMode) {
            auto now = std::chrono::steady_clock::now();
            auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastLive).count();
            if (elapsed > 1000) {
                captureScreen();
                runOCR();
                lastLive = now;
            }
        }
    }

    cv::destroyAllWindows();
    return 0;
}