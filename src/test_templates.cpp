#include <iostream>
#include <string>
#include <vector>
#include <opencv2/opencv.hpp>

#define ADB "C:\\adb\\platform-tools\\adb.exe"

// -------------------------------------------------------
// Test each template against a screenshot and draw results
// -------------------------------------------------------

struct Template {
    std::string name;
    std::string file;
    double threshold;
};

cv::Point findTemplate(const cv::Mat& screen, const cv::Mat& tmpl,
                       double threshold, const std::string& name) {
    if (tmpl.empty() || screen.empty()) {
        std::cout << "  [SKIP] " << name << " — template not loaded\n";
        return cv::Point(-1, -1);
    }
    cv::Mat result;
    cv::matchTemplate(screen, tmpl, result, cv::TM_CCOEFF_NORMED);
    double minVal, maxVal;
    cv::Point minLoc, maxLoc;
    cv::minMaxLoc(result, &minVal, &maxVal, &minLoc, &maxLoc);

    std::string status = (maxVal >= threshold) ? "FOUND" : "MISS ";
    std::cout << "  [" << status << "] " << name
              << " score=" << maxVal
              << " at (" << maxLoc.x << ", " << maxLoc.y << ")"
              << " threshold=" << threshold << "\n";

    return (maxVal >= threshold) ? maxLoc : cv::Point(-1, -1);
}

int main(int argc, char* argv[]) {
    // Take a fresh screenshot
    std::cout << "Taking screenshot...\n";
    system(ADB " exec-out screencap -p > test_screen.png");

    cv::Mat screen = cv::imread("test_screen.png");
    if (screen.empty()) {
        std::cerr << "ERROR: Could not load screenshot\n";
        return 1;
    }
    std::cout << "Screenshot size: " << screen.cols << "x" << screen.rows << "\n\n";

    // Draw output image for visual inspection
    cv::Mat display = screen.clone();

    // All templates to test
    std::vector<Template> templates = {
        { "base_icon",      "base_icon.png",      0.60 },
        { "base_icon2",     "base_icon2.png",     0.60 },
        { "attack_button",  "attack_button3.png",  0.75 },
        { "march_button",   "march_button.png",   0.80 },
    };

    // Color for each template box
    std::vector<cv::Scalar> colors = {
        cv::Scalar(0, 255, 0),    // green  - base_icon
        cv::Scalar(0, 200, 0),    // dark green - base_icon2
        cv::Scalar(0, 0, 255),    // red    - attack_button
        cv::Scalar(255, 0, 0),    // blue   - march_button
    };

    std::cout << "=== Template Match Results ===\n";

    for (int i = 0; i < (int)templates.size(); i++) {
        cv::Mat tmpl = cv::imread(templates[i].file);
        if (tmpl.empty()) {
            std::cout << "  [WARN] " << templates[i].file << " not found\n";
            continue;
        }

        cv::Point pos = findTemplate(screen, tmpl, templates[i].threshold, templates[i].name);

        if (pos.x != -1) {
            // Draw rectangle around match
            cv::Rect matchRect(pos.x, pos.y, tmpl.cols, tmpl.rows);
            cv::rectangle(display, matchRect, colors[i], 3);

            // Draw center dot
            cv::Point center(pos.x + tmpl.cols / 2, pos.y + tmpl.rows / 2);
            cv::circle(display, center, 8, colors[i], -1);

            // Draw label
            cv::putText(display, templates[i].name,
                cv::Point(pos.x, pos.y - 5),
                cv::FONT_HERSHEY_SIMPLEX, 0.7, colors[i], 2);
        }
    }

    // Save annotated result
    cv::imwrite("test_result.png", display);
    std::cout << "\nAnnotated screenshot saved to test_result.png\n";
    std::cout << "Green  = base_icon\n";
    std::cout << "Red    = attack_button\n";
    std::cout << "Blue   = march_button\n";

    // Also test different thresholds for base_icon
    std::cout << "\n=== Threshold Sweep for base_icon ===\n";
    cv::Mat baseIcon = cv::imread("attack_button3.png");
    if (!baseIcon.empty()) {
        cv::Mat result;
        cv::matchTemplate(screen, baseIcon, result, cv::TM_CCOEFF_NORMED);
        double minVal, maxVal;
        cv::Point maxLoc;
        cv::minMaxLoc(result, &minVal, &maxVal, nullptr, &maxLoc);
        std::cout << "  Best score: " << maxVal << " at (" << maxLoc.x << ", " << maxLoc.y << ")\n";
        std::cout << "  Would match at threshold: ";
        for (double t : {0.90, 0.85, 0.80, 0.75, 0.70, 0.65, 0.60, 0.55, 0.50}) {
            if (maxVal >= t) { std::cout << t << " "; }
        }
        std::cout << "\n";
    }

    return 0;
}