#include <iostream>
#include <string>
#include <vector>
#include <opencv2/opencv.hpp>
#include <opencv2/highgui.hpp>

#define ADB "C:\\adb\\platform-tools\\adb.exe"

// -------------------------------------------------------
// Threshold Trainer
// Use the sliders in the window to tune match thresholds.
// Press:
//   [N] = next template
//   [P] = prev template
//   [S] = save current screenshot
//   [R] = refresh screenshot from device
//   [Q] = quit and print final thresholds
// -------------------------------------------------------

struct Template {
    std::string name;
    std::string file;
    int threshold;   // 0-100 (divide by 100.0 for actual value)
};

// Global state for trackbar callbacks
cv::Mat g_screen;
cv::Mat g_display;
cv::Mat g_tmpl;
std::string g_currentName;
int g_threshold = 60;
int g_scale     = 100;   // scale template 50-150%

void redraw(int, void*) {
    if (g_screen.empty() || g_tmpl.empty()) return;

    double thresh = g_threshold / 100.0;

    // Scale template if needed
    cv::Mat tmpl;
    if (g_scale != 100) {
        double s = g_scale / 100.0;
        cv::resize(g_tmpl, tmpl, cv::Size(), s, s, cv::INTER_LINEAR);
    } else {
        tmpl = g_tmpl;
    }

    if (tmpl.cols > g_screen.cols || tmpl.rows > g_screen.rows) {
        std::cout << "  [WARN] Template larger than screen after scaling\n";
        return;
    }

    g_display = g_screen.clone();

    // Run template match
    cv::Mat result;
    cv::matchTemplate(g_screen, tmpl, result, cv::TM_CCOEFF_NORMED);

    double minVal, maxVal;
    cv::Point minLoc, maxLoc;
    cv::minMaxLoc(result, &minVal, &maxVal, &minLoc, &maxLoc);

    // Draw ALL matches above threshold in yellow
    for (int y = 0; y < result.rows; y++) {
        for (int x = 0; x < result.cols; x++) {
            if (result.at<float>(y, x) >= thresh) {
                cv::rectangle(g_display,
                    cv::Rect(x, y, tmpl.cols, tmpl.rows),
                    cv::Scalar(0, 255, 255), 2);
            }
        }
    }

    // Draw best match in green
    if (maxVal >= thresh) {
        cv::rectangle(g_display,
            cv::Rect(maxLoc.x, maxLoc.y, tmpl.cols, tmpl.rows),
            cv::Scalar(0, 255, 0), 3);
        cv::circle(g_display,
            cv::Point(maxLoc.x + tmpl.cols / 2, maxLoc.y + tmpl.rows / 2),
            8, cv::Scalar(0, 255, 0), -1);
    }

    // HUD overlay
    std::string status = (maxVal >= thresh) ? "FOUND" : "MISS";
    cv::Scalar statusColor = (maxVal >= thresh)
        ? cv::Scalar(0, 255, 0)
        : cv::Scalar(0, 0, 255);

    // Dark background bar for text
    cv::rectangle(g_display, cv::Rect(0, 0, g_display.cols, 70),
        cv::Scalar(0, 0, 0), cv::FILLED);

    cv::putText(g_display, "Template: " + g_currentName,
        cv::Point(10, 22), cv::FONT_HERSHEY_SIMPLEX, 0.65,
        cv::Scalar(255, 255, 255), 1);

    char buf[128];
    snprintf(buf, sizeof(buf), "Threshold: %.2f   Best score: %.4f   Scale: %d%%",
        thresh, maxVal, g_scale);
    cv::putText(g_display, buf,
        cv::Point(10, 45), cv::FONT_HERSHEY_SIMPLEX, 0.60,
        cv::Scalar(200, 200, 200), 1);

    cv::putText(g_display, status,
        cv::Point(10, 65), cv::FONT_HERSHEY_SIMPLEX, 0.65,
        statusColor, 2);

    // Resize for display (fit to ~900px height)
    cv::Mat disp;
    double displayScale = 900.0 / g_display.rows;
    cv::resize(g_display, disp, cv::Size(), displayScale, displayScale);
    cv::imshow("Threshold Trainer", disp);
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
    std::vector<Template> templates = {
        { "base_icon",       "S2bases/base_icon.png",       60 },
        { "base_icon2",      "S2bases/base_icon15.png",      60 },
        { "base_icon18fire", "S2bases/base_icon18fire.png", 60 },
        { "base_icon30fire", "S2bases/base_icon30.png",     60 },
        { "base_icon_blue",  "S2bases/base_icon30fire.png",  60 },
        { "attack_button",   "Gen/attack_button.png",       75 },
        { "march_button",    "Gen/march_button2.png",       80 },
    };

    captureScreen();
    if (g_screen.empty()) return 1;

    cv::namedWindow("Threshold Trainer", cv::WINDOW_AUTOSIZE);

    // Sliders
    cv::createTrackbar("Threshold %", "Threshold Trainer", &g_threshold, 100, redraw);
    cv::createTrackbar("Scale %",     "Threshold Trainer", &g_scale,     150, redraw);
    cv::setTrackbarMin("Scale %", "Threshold Trainer", 50);

    int idx = 0;

    auto loadTemplate = [&]() {
        g_currentName  = templates[idx].name;
        g_threshold    = templates[idx].threshold;
        g_scale        = 100;
        g_tmpl         = cv::imread(templates[idx].file);
        cv::setTrackbarPos("Threshold %", "Threshold Trainer", g_threshold);
        cv::setTrackbarPos("Scale %",     "Threshold Trainer", g_scale);
        if (g_tmpl.empty())
            std::cerr << "  [WARN] " << templates[idx].file << " not found\n";
        else
            std::cout << "  Loaded: " << templates[idx].file
                      << " (" << g_tmpl.cols << "x" << g_tmpl.rows << ")\n";
        redraw(0, nullptr);
    };

    loadTemplate();

    std::cout << "\n=== Controls ===\n";
    std::cout << "  [N] Next template\n";
    std::cout << "  [P] Prev template\n";
    std::cout << "  [R] Refresh screenshot from device\n";
    std::cout << "  [S] Save annotated screenshot\n";
    std::cout << "  [Q] Quit and print final thresholds\n\n";

    while (true) {
        int key = cv::waitKey(30) & 0xFF;

        if (key == 'q' || key == 'Q') {
            std::cout << "\n=== Final Thresholds (copy into your code) ===\n";
            for (auto& t : templates)
                printf("  { \"%s\", \"%s\", %.2f },\n",
                    t.name.c_str(), t.file.c_str(), t.threshold / 100.0);
            break;
        }
        if (key == 'n' || key == 'N') {
            templates[idx].threshold = g_threshold;  // save current before switching
            idx = (idx + 1) % (int)templates.size();
            std::cout << "[NEXT] " << templates[idx].name << "\n";
            loadTemplate();
        }
        if (key == 'p' || key == 'P') {
            templates[idx].threshold = g_threshold;
            idx = (idx - 1 + (int)templates.size()) % (int)templates.size();
            std::cout << "[PREV] " << templates[idx].name << "\n";
            loadTemplate();
        }
        if (key == 'r' || key == 'R') {
            templates[idx].threshold = g_threshold;
            captureScreen();
            redraw(0, nullptr);
        }
        if (key == 's' || key == 'S') {
            std::string fname = "trainer_result_" + g_currentName + ".png";
            cv::imwrite(fname, g_display);
            std::cout << "[SAVE] " << fname << "\n";
        }
    }

    cv::destroyAllWindows();
    return 0;
}