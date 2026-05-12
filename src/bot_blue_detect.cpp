#include <iostream>
#include <string>
#include <vector>
#include <chrono>
#include <thread>
#include <fstream>
#include <cstdlib>
#include <regex>
#include <ctime>
#include <algorithm>

#include <opencv2/opencv.hpp>
#define ADB "C:\\adb\\platform-tools\\adb.exe"

// -------------------------------------------------------
// CONFIG — edit these to match your targets
// -------------------------------------------------------

const std::vector<std::string> TARGET_CLAN_TAGS = { "[2CM]", "[ABC]", "[12kk]" };
const std::vector<std::string> TARGET_NAMES = { "Douglasd", "Big", "2fun4u", "Darth", "Home", "Eric tech", "Madjabi" };

const std::vector<std::pair<int,int>> COORDINATE_ZONES = {
    {500, 500}, {510, 500}, {520, 500},
    {500, 510}, {510, 510}, {520, 510}
};

const int SCREEN_W = 1600;
const int SCREEN_H = 900;


cv::Point g_lastBasePos = {-1, -1};

// -------------------------------------------------------
// Blue Detection Config
// -------------------------------------------------------

// HSV range for the blue color of bases (the steel-blue building color in the screenshot)
// Tune these if needed using the debug mask output
const cv::Scalar BLUE_LOW  = cv::Scalar(95,  60,  80);   // H, S, V lower bound
const cv::Scalar BLUE_HIGH = cv::Scalar(130, 255, 255);  // H, S, V upper bound

// Minimum blob area in pixels to count as a base candidate (filters noise)
const int MIN_BLOB_AREA = 200;

// UI exclusion margins: ignore pixels inside these edge bands (pixels from edge)
// Left panel buttons, right panel buttons, top bar, bottom bar
const int EXCLUDE_LEFT   = 120;   // left side buttons
const int EXCLUDE_RIGHT  = 200;   // right side buttons (Alliance, Mail, Inventory, etc.)
const int EXCLUDE_TOP    = 80;    // resource bar
const int EXCLUDE_BOTTOM = 180;   // heroes/base bar + news ticker

// -------------------------------------------------------
// findBlueClusters
// Returns a list of candidate tap points (center of each blue blob),
// sorted by blob area descending (biggest = most likely a base).
// Pass screen image (BGR). UI edges are masked out.
// -------------------------------------------------------

std::vector<cv::Point> findBlueClusters(const cv::Mat& screen, bool debugSave = false) {
    if (screen.empty()) return {};

    int W = screen.cols;
    int H = screen.rows;

    // 1. Build a UI-exclusion mask (white = area we care about)
    cv::Mat mask = cv::Mat::zeros(H, W, CV_8UC1);
    int x1 = EXCLUDE_LEFT;
    int y1 = EXCLUDE_TOP;
    int x2 = W - EXCLUDE_RIGHT;
    int y2 = H - EXCLUDE_BOTTOM;
    if (x2 > x1 && y2 > y1)
        cv::rectangle(mask, cv::Point(x1, y1), cv::Point(x2, y2), 255, cv::FILLED);

    // 2. Convert to HSV and threshold for blue
    cv::Mat hsv;
    cv::cvtColor(screen, hsv, cv::COLOR_BGR2HSV);

    cv::Mat blueMask;
    cv::inRange(hsv, BLUE_LOW, BLUE_HIGH, blueMask);

    // 3. Apply UI exclusion mask
    cv::bitwise_and(blueMask, mask, blueMask);

    // 4. Morphological cleanup: close small gaps, remove noise
    cv::Mat kernel = cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(7, 7));
    cv::morphologyEx(blueMask, blueMask, cv::MORPH_CLOSE, kernel);
    cv::morphologyEx(blueMask, blueMask, cv::MORPH_OPEN,
                     cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(3, 3)));

    if (debugSave) {
        cv::imwrite("debug_blue_mask.png", blueMask);
        // Also save annotated screen
        cv::Mat annotated = screen.clone();
        cv::rectangle(annotated, cv::Point(x1, y1), cv::Point(x2, y2),
                      cv::Scalar(0, 255, 0), 2);
        cv::imwrite("debug_blue_annotated.png", annotated);
        std::cout << "  [DEBUG] Saved debug_blue_mask.png and debug_blue_annotated.png\n";
    }

    // 5. Find connected components
    cv::Mat labels, stats, centroids;
    int numLabels = cv::connectedComponentsWithStats(blueMask, labels, stats, centroids);

    const int   HOME_CIRCLE_MIN_SIZE       = 40;
    const int   HOME_CIRCLE_MAX_SIZE       = 130;
    const float HOME_CIRCLE_MAX_SOLIDITY   = 0.35f;
    const float HOME_CIRCLE_MAX_ASPECT_DEV = 0.25f;

    // 6. Collect blobs above minimum area, sorted by area desc
    struct Blob { cv::Point center; int area; };
    std::vector<Blob> blobs;

    for (int i = 1; i < numLabels; i++) {
        int area = stats.at<int>(i, cv::CC_STAT_AREA);
        if (area < MIN_BLOB_AREA) continue;

        int bw = stats.at<int>(i, cv::CC_STAT_WIDTH);
        int bh = stats.at<int>(i, cv::CC_STAT_HEIGHT);
        int cx = static_cast<int>(centroids.at<double>(i, 0));
        int cy = static_cast<int>(centroids.at<double>(i, 1));

        float aspectDev = (float)std::abs(bw - bh) / (float)std::max(bw, bh);
        float solidity  = (float)area / (float)(bw * bh);

        bool isCircleSize = (bw >= HOME_CIRCLE_MIN_SIZE && bw <= HOME_CIRCLE_MAX_SIZE &&
                            bh >= HOME_CIRCLE_MIN_SIZE && bh <= HOME_CIRCLE_MAX_SIZE);
        bool isSquarish   = (aspectDev < HOME_CIRCLE_MAX_ASPECT_DEV);
        bool isHollow     = (solidity  < HOME_CIRCLE_MAX_SOLIDITY);

        if (isCircleSize && isSquarish && isHollow) continue;

        blobs.push_back({ cv::Point(cx, cy), area });
    }

    std::sort(blobs.begin(), blobs.end(),
              [](const Blob& a, const Blob& b){ return a.area > b.area; });

    std::vector<cv::Point> result;
    for (auto& b : blobs) {
        result.push_back(b.center);
        if (debugSave)
            std::cout << "  [BLOB] center=(" << b.center.x << "," << b.center.y
                      << ") area=" << b.area << "\n";
    }

    return result;
}

// -------------------------------------------------------
// Bot States
// -------------------------------------------------------

enum class BotState {
    FIND_TARGET,
    VERIFY_TARGET,
    ATTACK,
    CHECK_STAMINA,
    GET_STAMINA,
    CHECK_HP,
    TARGET_DEAD,
    RUN
};

// -------------------------------------------------------
// ADB Helpers
// -------------------------------------------------------

void adbTap(int x, int y) {
    int jx = (rand() % 11) - 5;
    int jy = (rand() % 11) - 5;
    std::string cmd = std::string(ADB) + " shell input tap "
        + std::to_string(x + jx) + " "
        + std::to_string(y + jy);
    system(cmd.c_str());
    std::this_thread::sleep_for(std::chrono::milliseconds(80 + rand() % 80));
}

void adbSwipe(int x1, int y1, int x2, int y2, int durationMs = 300) {
    std::string cmd = std::string(ADB) + " shell input swipe "
        + std::to_string(x1) + " " + std::to_string(y1) + " "
        + std::to_string(x2) + " " + std::to_string(y2) + " "
        + std::to_string(durationMs);
    system(cmd.c_str());
}

void captureScreen(const std::string& localPath = "screen.png") {
    std::string cmd = std::string(ADB) + " exec-out screencap -p > " + localPath;
    system(cmd.c_str());
}

void randomSleep(int minMs, int maxMs) {
    std::this_thread::sleep_for(
        std::chrono::milliseconds(minMs + rand() % (maxMs - minMs)));
}

// -------------------------------------------------------
// OCR using tesseract.exe command line
// -------------------------------------------------------

std::string ocrScreen(const std::string& imagePath = "screen.png") {
    cv::Mat screen = cv::imread(imagePath);
    if (screen.empty()) return "";

    int cropH = screen.rows / 2;
    cv::Mat cropped = screen(cv::Rect(0, 0, screen.cols, cropH));
    cv::imwrite("ocr_input.png", cropped);

    system("C:\\Tesseract\\tesseract.exe ocr_input.png ocr_output --psm 6 quiet");

    std::ifstream file("ocr_output.txt");
    if (!file.is_open()) return "";
    std::string text((std::istreambuf_iterator<char>(file)),
                      std::istreambuf_iterator<char>());
    file.close();
    return text;
}

std::string ocrScreenTimer(const std::string& imagePath = "screen.png") {
    cv::Mat screen = cv::imread(imagePath);
    if (screen.empty()) return "";

    int x = 110, y = 400, w = 150, h = 40;
    int binThresh = 150;

    cv::Mat cropped = screen(cv::Rect(x, y, w, h));

    cv::Mat upscaled, gray, blurred, thresh;
    cv::resize(cropped, upscaled, cv::Size(), 3.0, 3.0, cv::INTER_CUBIC);
    cv::cvtColor(upscaled, gray, cv::COLOR_BGR2GRAY);
    cv::GaussianBlur(gray, blurred, cv::Size(3, 3), 0);
    cv::threshold(blurred, thresh, binThresh, 255, cv::THRESH_BINARY_INV);

    cv::imwrite("ocr_input.png", thresh);

    system("C:\\Tesseract\\tesseract.exe ocr_input.png ocr_output --psm 8 -c tessedit_char_whitelist=0123456789: quiet");

    std::ifstream file("ocr_output.txt");
    if (!file.is_open()) return "";
    std::string text((std::istreambuf_iterator<char>(file)),
                      std::istreambuf_iterator<char>());
    file.close();
    return text;
}

int parseTimeToMs(const std::string& text) {
    std::regex timePattern(R"((\d{2}):(\d{2}):(\d{2}))");
    std::smatch match;
    if (std::regex_search(text, match, timePattern)) {
        int hours   = std::stoi(match[1]);
        int minutes = std::stoi(match[2]);
        int seconds = std::stoi(match[3]);
        return ((hours * 3600) + (minutes * 60) + seconds) * 1000;
    }
    return 20000;
}

// -------------------------------------------------------
// OpenCV Helpers
// -------------------------------------------------------

cv::Point findTemplate(const cv::Mat& screen, const cv::Mat& tmpl,
                       double threshold = 0.80, const std::string& debugName = "") {
    if (tmpl.empty() || screen.empty()) return cv::Point(-1, -1);
    cv::Mat result;
    cv::matchTemplate(screen, tmpl, result, cv::TM_CCOEFF_NORMED);
    double minVal, maxVal;
    cv::Point minLoc, maxLoc;
    cv::minMaxLoc(result, &minVal, &maxVal, &minLoc, &maxLoc);
    if (!debugName.empty())
        std::cout << "  [DEBUG] " << debugName << " score="
                  << maxVal << " at (" << maxLoc.x << "," << maxLoc.y << ")\n";
    return (maxVal >= threshold) ? maxLoc : cv::Point(-1, -1);
}

// Add near your other config constants at the top:
// HSV range for the orange-red radial menu buttons
const cv::Scalar RED_LOW1  = cv::Scalar(0,   150, 150);
const cv::Scalar RED_HIGH1 = cv::Scalar(15,  255, 255);
const cv::Scalar RED_LOW2  = cv::Scalar(165, 150, 150);  // red wraps in HSV
const cv::Scalar RED_HIGH2 = cv::Scalar(180, 255, 255);

cv::Point findLeftmostRedCircle(const cv::Mat& screen) {
    cv::Mat hsv, mask1, mask2, redMask;
    cv::cvtColor(screen, hsv, cv::COLOR_BGR2HSV);
    cv::inRange(hsv, RED_LOW1, RED_HIGH1, mask1);
    cv::inRange(hsv, RED_LOW2, RED_HIGH2, mask2);
    cv::bitwise_or(mask1, mask2, redMask);

    // Morphological cleanup
    cv::Mat kernel = cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(5, 5));
    cv::morphologyEx(redMask, redMask, cv::MORPH_CLOSE, kernel);

    cv::Mat labels, stats, centroids;
    int numLabels = cv::connectedComponentsWithStats(redMask, labels, stats, centroids);

    cv::Point leftmost(-1, -1);
    int leftmostX = INT_MAX;

    for (int i = 1; i < numLabels; i++) {
        int area = stats.at<int>(i, cv::CC_STAT_AREA);
        int bw   = stats.at<int>(i, cv::CC_STAT_WIDTH);
        int bh   = stats.at<int>(i, cv::CC_STAT_HEIGHT);
        if (area < 800) continue;  // too small, ignore noise

        // Must be roughly circular (aspect ratio close to 1)
        float aspect = (float)std::min(bw, bh) / (float)std::max(bw, bh);
        if (aspect < 0.65f) continue;  // too elongated, not a circle button

        int cx = static_cast<int>(centroids.at<double>(i, 0));
        int cy = static_cast<int>(centroids.at<double>(i, 1));

        if (cx < leftmostX) {
            leftmostX = cx;
            leftmost  = cv::Point(cx, cy);
        }
    }

    if (leftmost.x != -1)
        std::cout << "  [RED] Leftmost circle at (" << leftmost.x << "," << leftmost.y << ")\n";
    else
        std::cout << "  [RED] No red circle found, falling back to offset\n";

    return leftmost;
}

bool containsTarget(const std::string& ocrText) {
    for (const auto& tag : TARGET_CLAN_TAGS)
        if (ocrText.find(tag) != std::string::npos) {
            std::cout << "  [MATCH] Clan tag: " << tag << "\n";
            return true;
        }
    for (const auto& name : TARGET_NAMES)
        if (ocrText.find(name) != std::string::npos) {
            std::cout << "  [MATCH] Name: " << name << "\n";
            return true;
        }
    return false;
}

int parseHP(const std::string& ocrText) {
    size_t slashPos = ocrText.find('/');
    if (slashPos == std::string::npos) return -1;
    std::string hpStr = "";
    for (int i = (int)slashPos - 1; i >= 0; i--) {
        char c = ocrText[i];
        if (isdigit(c) || c == ',') hpStr = c + hpStr;
        else if (!hpStr.empty()) break;
    }
    hpStr.erase(remove(hpStr.begin(), hpStr.end(), ','), hpStr.end());
    if (hpStr.empty()) return -1;
    try { return std::stoi(hpStr); }
    catch (...) { return -1; }
}

// -------------------------------------------------------
// Map Navigation
// -------------------------------------------------------

void gotoCoordinate(int gameX, int gameY) {
    std::cout << "[NAV] Going to (" << gameX << ", " << gameY << ")\n";
}

void panMap(int dx, int dy) {
    int cx = SCREEN_W / 4;
    int cy = SCREEN_H / 4;
    adbSwipe(cx, cy, cx + dx, cy + dy, 600);
    randomSleep(200, 300);
}

// -------------------------------------------------------
// Main
// -------------------------------------------------------

int main() {
    srand(static_cast<unsigned int>(time(nullptr)));

    std::vector<cv::Point> rejectedPositions;

    auto isRejected = [&](cv::Point p) {
        for (auto& r : rejectedPositions)
            if (abs(r.x - p.x) < 50 && abs(r.y - p.y) < 50) return true;
        return false;
    };

    // Templates still used for attack/march/stamina buttons — NOT for base finding
    cv::Mat tmplAttackBtn = cv::imread("Gen/attack_button2.png");
    cv::Mat tmplMarchBtn  = cv::imread("Gen/march_button.png");
    cv::Mat tmplMarchBtn2 = cv::imread("Gen/march_button2.png");
    cv::Mat tmplStamina   = cv::imread("Gen/stamina.png");

    if (tmplAttackBtn.empty()) std::cerr << "WARNING: attack_button2.png not found\n";
    if (tmplMarchBtn.empty())  std::cerr << "WARNING: march_button.png not found\n";
    if (tmplMarchBtn2.empty()) std::cerr << "WARNING: march_button2.png not found\n";
    if (tmplStamina.empty())   std::cerr << "WARNING: stamina.png not found\n";

    BotState state = BotState::FIND_TARGET;
    int zoneIndex  = 0;
    int panCount   = 0;

    // Tracks which blue-cluster candidate we're trying in the current view
    // so we can skip to the next one if VERIFY fails
    std::vector<cv::Point> currentCandidates;
    int candidateIndex = 0;

    std::cout << "=== Last War Bot Started (Blue Cluster Detection) ===\n";
    std::cout << "Targets: ";
    for (auto& t : TARGET_CLAN_TAGS) std::cout << t << " ";
    for (auto& n : TARGET_NAMES)     std::cout << n << " ";
    std::cout << "\n";
    std::cout << "Blue HSV range: [" << BLUE_LOW  << "] to [" << BLUE_HIGH << "]\n";
    std::cout << "UI exclusion: L=" << EXCLUDE_LEFT << " R=" << EXCLUDE_RIGHT
              << " T=" << EXCLUDE_TOP << " B=" << EXCLUDE_BOTTOM << "\n\n";

    while (true) {
        captureScreen();
        cv::Mat screen = cv::imread("screen.png");
        if (screen.empty()) {
            std::cerr << "WARNING: Empty screenshot, retrying...\n";
            randomSleep(500, 800);
            continue;
        }

        switch (state) {

        // ------------------------------------------------
        case BotState::FIND_TARGET: {
            std::cout << "[FIND_TARGET] Zone=" << zoneIndex
                      << " pan=" << panCount
                      << " candidates left=" << (int)currentCandidates.size() - candidateIndex
                      << "\n";

            // Navigate to zone on first pan of a new zone
            if (panCount == 0 && zoneIndex < (int)COORDINATE_ZONES.size()) {
                gotoCoordinate(COORDINATE_ZONES[zoneIndex].first,
                               COORDINATE_ZONES[zoneIndex].second);
                captureScreen();
                screen = cv::imread("screen.png");
            }

            // Scan for blue clusters if we have no candidates queued
            if (candidateIndex >= (int)currentCandidates.size()) {
                // Save debug mask on first scan so you can tune HSV values
                bool doDebug = (panCount == 0 && zoneIndex == 0);
                currentCandidates = findBlueClusters(screen, doDebug);
                candidateIndex = 0;
                std::cout << "  Found " << currentCandidates.size()
                          << " blue cluster(s) on screen\n";
            }

            // Try candidates in order (largest blue blob first)
            bool tappedSomething = false;
            while (candidateIndex < (int)currentCandidates.size()) {
                cv::Point pt = currentCandidates[candidateIndex];
                candidateIndex++;

                if (isRejected(pt)) {
                    std::cout << "  Skipping rejected blob at ("
                              << pt.x << "," << pt.y << ")\n";
                    continue;
                }

                std::cout << "  Tapping blue cluster at ("
                          << pt.x << "," << pt.y << ")\n";
                g_lastBasePos = pt;
                adbTap(pt.x, pt.y);
                randomSleep(800, 1200);
                state = BotState::VERIFY_TARGET;
                tappedSomething = true;
                break;
            }

            if (!tappedSomething) {
                // No candidates left on this view — pan and rescan
                currentCandidates.clear();
                candidateIndex = 0;

                int panDirs[4][2] = {{800,0},{0,800},{-800,0},{0,-800}};
                int dir = panCount % 4;
                panMap(panDirs[dir][0], panDirs[dir][1]);
                panCount++;
                std::cout << "  No candidates, panning direction " << dir << "\n";

                if (panCount >= 8) {
                    panCount = 0;
                    zoneIndex = (zoneIndex + 1) % (int)COORDINATE_ZONES.size();
                    std::cout << "  Moving to zone " << zoneIndex << "\n";
                }
            }
            break;
        }

        // ------------------------------------------------
        case BotState::VERIFY_TARGET: {
            std::cout << "[VERIFY] Running OCR on popup...\n";
            std::string text = ocrScreen("screen.png");
            std::cout << "  OCR result: " << text.substr(0, 80) << "\n";
            state = BotState::ATTACK;
            break;
            if (containsTarget(text)) {
                std::cout << "  Target confirmed!\n";
                rejectedPositions.clear();
                state = BotState::ATTACK;
            } else {
                std::cout << "  Not a target — blacklisting and trying next candidate\n";
                rejectedPositions.push_back(g_lastBasePos);
                // Close any popup that opened
                adbTap(10, 610);
                randomSleep(300, 500);
                // Go back and try next candidate without re-panning
                state = BotState::FIND_TARGET;
            }
            break;
        }

        // ------------------------------------------------
        case BotState::RUN: {
            std::cout << "[RUN] Running in test mode...\n";
            adbTap(850, 1400);
            std::this_thread::sleep_for(std::chrono::seconds(10));
            break;
        }

        // ------------------------------------------------
        case BotState::ATTACK: {
            std::cout << "[ATTACK] Sending Squad...\n";
            randomSleep(100, 200);

            if (g_lastBasePos.x == -1) {
                std::cout << "  No base position recorded, returning to search\n";
                state = BotState::FIND_TARGET;
                break;
            }

            // Find the leftmost red circle (attack button) on screen
            captureScreen();
            cv::Mat scr = cv::imread("screen.png");
            cv::Point redBtn = findLeftmostRedCircle(scr);

            adbTap(redBtn.x, redBtn.y);
            randomSleep(750, 1000);

            adbTap(500, 1200);
            int marchMs = 20000;
            for (int attempt = 0; attempt < 4; attempt++) {
                std::string marchText = ocrScreenTimer("screen.png");
                marchMs = parseTimeToMs(marchText);
                std::cout << "  [OCR] attempt=" << attempt
                        << " raw=[" << marchText << "] -> " << marchMs / 1000 << "s\n";
                if (marchMs != 20000) break;
                randomSleep(800, 1000);
                captureScreen();
            }

            std::cout << "  March time: " << marchMs / 1000 << "s\n";
            std::this_thread::sleep_for(std::chrono::milliseconds(marchMs));

            state = BotState::CHECK_HP;
            break;
        }

        // ------------------------------------------------
        case BotState::CHECK_STAMINA: {
            std::cout << "[CHECK_STAMINA] Checking stamina...\n";
            for (int attempt = 0; attempt < 2; attempt++) {
                std::string marchText = ocrScreenTimer("screen.png");
                int stamina = parseTimeToMs(marchText);
                std::cout << "  Stamina left: " << stamina << "\n";
                if (stamina == 0) state = BotState::GET_STAMINA;
                else break;
                captureScreen();
            }
            state = BotState::CHECK_HP;
            break;
        }

        // ------------------------------------------------
        case BotState::GET_STAMINA: {
            std::cout << "[GET_STAMINA] Using stamina potion...\n";
            adbTap(850, 1400);

            cv::Point staminaPos = findTemplate(cv::imread("screen.png"), tmplStamina, 0.5, "stamina");
            if (staminaPos.x != -1) {
                adbTap(staminaPos.x + tmplStamina.cols / 2 + 30,
                       staminaPos.y + tmplStamina.rows / 2 + 30);
                randomSleep(100, 200);
                std::cout << "  Stamina potion used!\n";
            } else {
                std::cout << "  Stamina potion not found!\n";
            }

            adbTap(20, 1510);
            state = BotState::CHECK_HP;
            break;
        }

        // ------------------------------------------------
        case BotState::CHECK_HP: {
            std::cout << "[CHECK_HP] Checking if base still has blue pixels...\n";

            captureScreen();
            cv::Mat scr = cv::imread("screen.png");

            int boxSize = 80;
            int bx = std::max(0, g_lastBasePos.x - boxSize / 2);
            int by = std::max(0, g_lastBasePos.y - boxSize / 2);
            int bw = std::min(boxSize, scr.cols - bx);
            int bh = std::min(boxSize, scr.rows - by);

            cv::Mat baseRegion = scr(cv::Rect(bx, by, bw, bh));
            cv::imwrite("debug_hp_check.png", baseRegion);

            cv::Mat hsv, blueMask;
            cv::cvtColor(baseRegion, hsv, cv::COLOR_BGR2HSV);
            cv::inRange(hsv, BLUE_LOW, BLUE_HIGH, blueMask);
            int bluePixels = cv::countNonZero(blueMask);

            std::cout << "  Blue pixels in base region: " << bluePixels << "\n";

            const int BLUE_ALIVE_THRESHOLD = 50;

            if (bluePixels < BLUE_ALIVE_THRESHOLD) {
                std::cout << "  No blue remaining — base destroyed.\n";
                state = BotState::TARGET_DEAD;
            } else {
                std::cout << "  Blue still present — re-tapping base for radial menu.\n";
                adbTap(g_lastBasePos.x, g_lastBasePos.y);
                randomSleep(600, 900);
                // Now scan for the red attack button again
                captureScreen();
                cv::Mat scr2 = cv::imread("screen.png");
                cv::Point redBtn = findLeftmostRedCircle(scr2);
                adbTap(redBtn.x, redBtn.y);
                
                randomSleep(100, 200);
                state = BotState::ATTACK;
            }
            break;
        }

        // ------------------------------------------------
        case BotState::TARGET_DEAD: {
            std::cout << "[TARGET_DEAD] Finding new target...\n";
            adbTap(50, 400);
            randomSleep(500, 800);
            // Reset candidates so next search scans fresh
            currentCandidates.clear();
            candidateIndex = 0;
            panCount = 0;
            state = BotState::FIND_TARGET;
            break;
        }

        } // end switch

        randomSleep(100, 200);
    }

    return 0;
}