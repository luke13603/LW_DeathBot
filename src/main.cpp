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
const std::vector<std::string> TARGET_CLAN_TAGS = { "[2CM]", "[ABC]", "[12kk]" };

// Players WITHOUT clan tags — just their name
// Instead of full name, use a unique substring
const std::vector<std::string> TARGET_NAMES = { "Douglasd", "Big", "2fun4u", "Darth", "Home", "Eric tech", "Madjabi" };

const std::vector<std::pair<int,int>> COORDINATE_ZONES = {
    {500, 500}, {510, 500}, {520, 500},
    {500, 510}, {510, 510}, {520, 510}
};

const int SCREEN_W = 1600;
const int SCREEN_H = 900;

cv::Point g_lastBasePos = {-1, -1};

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

std::string ocrScreenTimer(const std::string& imagePath = "screen.png") {
    cv::Mat screen = cv::imread(imagePath);
    if (screen.empty()) return "";

    int x = 110, y = 400, w = 150, h = 40;
    int binThresh = 150;  // from trainer output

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
    int cx = SCREEN_W / 4;  // 450
    int cy = SCREEN_H / 4;  // 800
    adbSwipe(cx, cy, cx + dx, cy + dy, 600);  // slower swipe = more control
    randomSleep(200, 300);  // give map time to settle
}

// -------------------------------------------------------
// Main
// -------------------------------------------------------

int main() {
    srand(static_cast<unsigned int>(time(nullptr)));
    // Add near the top of main()
    std::vector<cv::Point> rejectedPositions;

    auto isRejected = [&](cv::Point p) {
        for (auto& r : rejectedPositions)
            if (abs(r.x - p.x) < 50 && abs(r.y - p.y) < 50) return true;
        return false;
    };
    cv::Mat tmplAttackBtn = cv::imread("Gen/attack_button2.png");
    cv::Mat tmplMarchBtn  = cv::imread("Gen/march_button.png");
    cv::Mat tmplMarchBtn2 = cv::imread("Gen/march_button2.png");
    cv::Mat tmplBaseIcon  = cv::imread("S2bases/base_icon.png");
    cv::Mat tmplBaseIcon2 = cv::imread("S2bases/base_icon30.png");
    cv::Mat tmplBaseIcon3 = cv::imread("S2bases/base_icon18fire.png");
    cv::Mat tmplBaseIcon4 = cv::imread("S2bases/base_icon15.png");
    cv::Mat tmplBaseIcon5 = cv::imread("S2bases/base_icon30fire.png");
    cv::Mat tmplStamina  = cv::imread("Gen/stamina.png");

    // Warn about missing templates but don't exit
    // so you can still build and test ADB connectivity
    if (tmplAttackBtn.empty()) std::cerr << "WARNING: attack_button.png not found\n";
    if (tmplMarchBtn.empty())  std::cerr << "WARNING: march_button.png not found\n";
    if (tmplBaseIcon.empty())  std::cerr << "WARNING: base_icon.png not found\n";
    if (tmplMarchBtn2.empty()) std::cerr << "WARNING: base_icon30.png not found\n";
    if (tmplBaseIcon3.empty()) std::cerr << "WARNING: base_icon18fire.png not found\n";
    if (tmplBaseIcon4.empty()) std::cerr << "WARNING: base_icon15.png not found\n";
    if (tmplBaseIcon5.empty()) std::cerr << "WARNING: base_icon30fire.png not found\n";
    if (tmplStamina.empty())  std::cerr << "WARNING: stamina.png not found\n";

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

           cv::Point basePos = findTemplate(screen, tmplBaseIcon, 0.7, "base_icon");
            if (basePos.x == -1)
                basePos = findTemplate(screen, tmplBaseIcon2, 0.7, "base_icon30");
            if(basePos.x == -1)
                basePos = findTemplate(screen, tmplBaseIcon3, 0.7, "base_icon18fire");
            if(basePos.x == -1)
                basePos = findTemplate(screen, tmplBaseIcon4, 0.75, "base_icon15");
            if(basePos.x == -1)
                basePos = findTemplate(screen, tmplBaseIcon5, 0.75, "base_icon30fire");
            if (basePos.x != -1) {
                if (isRejected(basePos)) {
                    g_lastBasePos = basePos;
                    std::cout << "  Skipping already-rejected base at ("
                            << basePos.x << "," << basePos.y << ")\n";
                    // pan and try again
                    int panDirs[4][2] = {{80,0},{0,80},{-80,0},{0,-80}};
                    int dir = panCount % 4;
                    panMap(panDirs[dir][0], panDirs[dir][1]);
                    panCount++;
                    break;
                }
                std::cout << "  Base found at ("
                          << basePos.x << "," << basePos.y << ") tapping...\n";
                adbTap(basePos.x + tmplBaseIcon.cols / 2,
                       basePos.y + (tmplBaseIcon.rows / 2) + 90);
                randomSleep(800, 1200);
                state = BotState::VERIFY_TARGET;
            } else {
                // Pan in a cross pattern around current zone
                int panDirs[4][2] = {{800,0},{0,800},{-800,0},{0,-800}};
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
            state = BotState::ATTACK;

            if (containsTarget(text)) {
                rejectedPositions.clear();  // clear on successful attack
                state = BotState::ATTACK;

            } else {
                state = BotState::ATTACK;
                //std::cout << "  Not a target, blacklisting position.\n";
                /*rejectedPositions.push_back(g_lastBasePos);
                state = BotState::ATTACK;
                adbTap(10, 610);

                state = BotState::FIND_TARGET;*/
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
            randomSleep(100, 200);

            captureScreen();
            cv::Mat scr = cv::imread("screen.png");

            cv::Point attackPos = findTemplate(scr, tmplAttackBtn, 0.45, "attack_btn");
            if (attackPos.x == -1) {
                std::cout << "  Attack button not found, retrying...\n";
                state = BotState::FIND_TARGET;
                break;
            }
            adbTap(attackPos.x + tmplAttackBtn.cols / 2,
                attackPos.y + tmplAttackBtn.rows / 2 + 30);
            randomSleep(100, 200);

            // Capture march screen and read the timer
            captureScreen();
            scr = cv::imread("screen.png");


            //Why the fuck did i have this be a search for function instead
            //of one line since the march button is always in the same place
            //i dont fucking know
            //fuck my big chungus life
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

        case BotState::CHECK_STAMINA: {
            std::cout << "[CHECK_STAMINA] Checking if we have enough stamina...\n";
            // Implementation for checking stamina

            for (int attempt = 0; attempt < 2; attempt++) {
                std::string marchText = ocrScreenTimer("screen.png");
                int stamina = parseTimeToMs(marchText);
                std::cout << "  Stamina left" << stamina
                        << " raw=[" << stamina << "]\n";
                if (stamina == 0) state = BotState::GET_STAMINA;
                else break;
                captureScreen();
            }

            state = BotState::CHECK_HP;
            break;
        }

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

        case BotState::CHECK_HP: {
            std::cout << "[CHECK_HP] Tapping base at known center position...\n";

            // Tap the base — game centers it at (450, 720) after march
            adbTap(450, 720);
            randomSleep(150, 200);

            // Check if attack button appeared
            captureScreen();
            cv::Mat scr = cv::imread("screen.png");
            cv::Point attackPos = findTemplate(scr, tmplAttackBtn, 0.4, "attack_btn");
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