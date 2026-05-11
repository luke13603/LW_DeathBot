#include <iostream>
#include <string>
#include <vector>
#include <chrono>
#include <thread>
#include <fstream>
#include <cstdlib>
#include <regex>
#include <ctime>

#include <opencv2/opencv.hpp>
#define ADB "C:\\adb\\platform-tools\\adb.exe"

// -------------------------------------------------------
// CONFIG — edit these to match your targets
// -------------------------------------------------------

// Players WITH clan tags — bot looks for [TAG] in popup
const std::vector<std::string> TARGET_CLAN_TAGS = { "[2CM]", "[ABC]" };

// Players WITHOUT clan tags — just their name
// Instead of full name, use a unique substring
const std::vector<std::string> TARGET_NAMES = { "Douglasd", "kingming", "2fun4u" };

const std::vector<std::pair<int,int>> COORDINATE_ZONES = {
    {500, 500}, {510, 500}, {520, 500},
    {500, 510}, {510, 510}, {520, 510}
};

const int SCREEN_W = 1600;
const int SCREEN_H = 900;

// -------------------------------------------------------
// Bot States
// -------------------------------------------------------

enum class BotState {
    FIND_TARGET,
    VERIFY_TARGET,
    ATTACK,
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
    // Crop just the popup area where name/clan tag appears
    // Load image, crop top portion where popup text shows
    cv::Mat screen = cv::imread(imagePath);
    if (screen.empty()) return "";

    // Crop the popup region — top half of screen where name appears
    int cropH = screen.rows / 2;
    cv::Mat cropped = screen(cv::Rect(0, 0, screen.cols, cropH));
    cv::imwrite("ocr_input.png", cropped);

    // Run tesseract on the cropped image
    system("C:\\Tesseract\\tesseract.exe ocr_input.png ocr_output --psm 6 quiet");

    // Read the output file
    std::ifstream file("ocr_output.txt");
    if (!file.is_open()) return "";
    std::string text((std::istreambuf_iterator<char>(file)),
                      std::istreambuf_iterator<char>());
    file.close();
    return text;
}

int parseTimeToMs(const std::string& text) {
    // Look for pattern HH:MM:SS or MM:SS
    std::regex timePattern(R"((\d{2}):(\d{2}):(\d{2}))");
    std::smatch match;
    if (std::regex_search(text, match, timePattern)) {
        int hours   = std::stoi(match[1]);
        int minutes = std::stoi(match[2]);
        int seconds = std::stoi(match[3]);
        return ((hours * 3600) + (minutes * 60) + seconds) * 1000;
    }
    // Fallback if no timer found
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

// -------------------------------------------------------
// Simple text search in image using pixel color detection
// Used as placeholder until Tesseract is linked
// -------------------------------------------------------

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

    // TODO: replace these tap coordinates after you calibrate them
    /*adbTap(54, 1800);       // Goto button on map UI
    randomSleep(500, 800);

    adbTap(400, 960);       // X input field
    randomSleep(200, 400);
    system(("adb shell input text " + std::to_string(gameX)).c_str());
    randomSleep(200, 400);

    adbTap(680, 960);       // Y input field
    randomSleep(200, 400);
    system(("adb shell input text " + std::to_string(gameY)).c_str());
    randomSleep(200, 400);

    adbTap(860, 960);       // Confirm button
    randomSleep(1000, 1500);*/
}

void panMap(int dx, int dy) {
    int cx = SCREEN_W / 2, cy = SCREEN_H / 2;
    adbSwipe(cx, cy, cx + dx, cy + dy, 400);
    randomSleep(300, 500);
}

// -------------------------------------------------------
// Main
// -------------------------------------------------------

int main() {
    srand(static_cast<unsigned int>(time(nullptr)));

    // Load templates
    cv::Mat tmplAttackBtn = cv::imread("attack_button.png");
    cv::Mat tmplMarchBtn  = cv::imread("march_button.png");
    cv::Mat tmplBaseIcon  = cv::imread("base_icon.png");
    cv::Mat tmplBaseIcon2 = cv::imread("base_icon2.png");

    // Warn about missing templates but don't exit
    // so you can still build and test ADB connectivity
    if (tmplAttackBtn.empty()) std::cerr << "WARNING: attack_button.png not found\n";
    if (tmplMarchBtn.empty())  std::cerr << "WARNING: march_button.png not found\n";
    if (tmplBaseIcon.empty())  std::cerr << "WARNING: base_icon.png not found\n";

    BotState state  = BotState::FIND_TARGET;
    int zoneIndex   = 0;
    int panCount    = 0;
    int currentHP   = -1;

    std::cout << "=== Last War Bot Started ===\n";
    std::cout << "Targets: ";
    for (auto& t : TARGET_CLAN_TAGS) std::cout << t << " ";
    for (auto& n : TARGET_NAMES)     std::cout << n << " ";
    std::cout << "\n";

    while (true) {
        captureScreen();
        cv::Mat screen = cv::imread("screen.png");
        if (screen.empty()) {
            std::cerr << "WARNING: Empty screenshot, retrying...\n";
            randomSleep(500, 800);
            continue;
        }

        switch (state) {

        case BotState::FIND_TARGET: {
            std::cout << "[FIND_TARGET] Zone " << zoneIndex
                      << " pan " << panCount << "\n";

            if (panCount == 0 && zoneIndex < (int)COORDINATE_ZONES.size()) {
                gotoCoordinate(COORDINATE_ZONES[zoneIndex].first,
                               COORDINATE_ZONES[zoneIndex].second);
                captureScreen();
                screen = cv::imread("screen.png");
            }

           cv::Point basePos = findTemplate(screen, tmplBaseIcon, 0.50, "base_icon");
            if (basePos.x == -1)
                basePos = findTemplate(screen, tmplBaseIcon2, 0.50, "base_icon2");
            if (basePos.x != -1) {
                std::cout << "  Base found at ("
                          << basePos.x << "," << basePos.y << ") tapping...\n";
                adbTap(basePos.x + tmplBaseIcon.cols / 2,
                       basePos.y + (tmplBaseIcon.rows / 2) + 90);
                randomSleep(800, 1200);
                state = BotState::VERIFY_TARGET;
            } else {
                // Pan in a cross pattern around current zone
                int panDirs[4][2] = {{150,0},{0,150},{-150,0},{0,-150}};
                int dir = panCount % 4;
                panMap(panDirs[dir][0], panDirs[dir][1]);
                panCount++;

                if (panCount >= 8) {
                    panCount = 0;
                    zoneIndex = (zoneIndex + 1) % (int)COORDINATE_ZONES.size();
                    std::cout << "  Moving to zone " << zoneIndex << "\n";
                }
            }
            break;
        }

        case BotState::VERIFY_TARGET: {
            std::cout << "[VERIFY] Running OCR on popup...\n";
            std::string text = ocrScreen("screen.png");
            std::cout << "  OCR result: " << text.substr(0, 80) << "\n";

            if (containsTarget(text)) {
                std::cout << "  Target confirmed!\n";
                state = BotState::ATTACK;
            } else {
                std::cout << "  Not a target, closing popup.\n";
                adbTap(50, 400);
                randomSleep(400, 600);
                state = BotState::FIND_TARGET;
            }
            break;
        }

        case BotState::RUN: {
            std::cout << "[RUN] Running in test mode...\n";
            adbTap(850, 1400);
            

            std::this_thread::sleep_for(std::chrono::seconds(10));
            break;
        }

        case BotState::ATTACK: {
            std::cout << "[ATTACK] Sending Squad 1...\n";
            randomSleep(1500, 2000);

            captureScreen();
            cv::Mat scr = cv::imread("screen.png");

            cv::Point attackPos = findTemplate(scr, tmplAttackBtn, 0.70, "attack_btn");
            if (attackPos.x == -1) {
                std::cout << "  Attack button not found, retrying...\n";
                state = BotState::FIND_TARGET;
                break;
            }
            adbTap(attackPos.x + tmplAttackBtn.cols / 2,
                attackPos.y + tmplAttackBtn.rows / 2 + 30);
            randomSleep(1500, 2000);

            // Capture march screen and read the timer
            captureScreen();
            scr = cv::imread("screen.png");

            // OCR the march screen to get travel time
            std::string marchText = ocrScreen("screen.png");
            int marchMs = parseTimeToMs(marchText);
            std::cout << "  March time detected: " << marchMs / 1000 << "s\n";

            // Find and tap March button
            cv::Point marchPos = findTemplate(scr, tmplMarchBtn, 0.80, "march_btn");
            if (marchPos.x != -1) {
                adbTap(marchPos.x + tmplMarchBtn.cols / 2 + 30,
                    marchPos.y + tmplMarchBtn.rows / 2 + 100);
                randomSleep(600, 900);
                std::cout << "  Marching!\n";
            } else {
                std::cout << "  March button not found!\n";
                state = BotState::FIND_TARGET;
                break;
            }

            // Wait for march travel time + 3 second buffer for combat
            int waitMs = marchMs + 1000;
            std::cout << "  Waiting " << waitMs / 1000 << "s for squad to arrive...\n";
            std::this_thread::sleep_for(std::chrono::milliseconds(waitMs));

            state = BotState::CHECK_HP;
            break;
        }

        case BotState::CHECK_HP: {
            std::cout << "[CHECK_HP] Tapping base at known center position...\n";

            // Dismiss any open UI first (teleport popup etc)
            adbTap(50, 300);
            randomSleep(500, 800);

            // Tap the base — game centers it at (450, 720) after march
            adbTap(450, 720);
            randomSleep(1500, 2000);

            // Check if attack button appeared
            captureScreen();
            cv::Mat scr = cv::imread("screen.png");
            cv::Point attackPos = findTemplate(scr, tmplAttackBtn, 0.75, "attack_btn");
            if (attackPos.x == -1) {
                std::cout << "  No attack button — base destroyed.\n";
                state = BotState::TARGET_DEAD;
            } else {
                std::cout << "  Base alive — attacking again.\n";
                state = BotState::ATTACK;
            }
            break;
        }

        case BotState::TARGET_DEAD: {
            std::cout << "[TARGET_DEAD] Finding new target...\n";
            adbTap(50, 400);
            randomSleep(500, 800);
            panCount = 0;
            state = BotState::FIND_TARGET;
            break;
        }

        } // end switch

        randomSleep(100, 200);
    }

    return 0;
}