#include <iostream>
#include <string>
#include <vector>
#include <fstream>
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

// -------------------------------------------------------
// Crop Region Tester — adjust x,y,w,h until timer lines up
// -------------------------------------------------------

void testCropRegion(const cv::Mat& screen, int x, int y, int w, int h) {
    std::cout << "\n=== Crop Region Test (" << x << ", " << y << ", " << w << ", " << h << ") ===\n";

    if (x < 0 || y < 0 || x + w > screen.cols || y + h > screen.rows) {
        std::cerr << "  [ERROR] Crop region out of bounds! Screen is "
                  << screen.cols << "x" << screen.rows << "\n";
        return;
    }

    // Draw red box on full screen copy and save
    cv::Mat fullPreview = screen.clone();
    cv::rectangle(fullPreview, cv::Rect(x, y, w, h), cv::Scalar(0, 0, 255), 3);
    cv::putText(fullPreview, "OCR region",
        cv::Point(x, y - 8), cv::FONT_HERSHEY_SIMPLEX, 0.7, cv::Scalar(0, 0, 255), 2);
    cv::imwrite("full_preview.png", fullPreview);

    // Save the raw crop
    cv::Mat cropped = screen(cv::Rect(x, y, w, h)).clone();
    cv::imwrite("crop_raw.png", cropped);

    // Upscale + threshold for OCR
    cv::Mat upscaled, gray, thresh;
    cv::resize(cropped, upscaled, cv::Size(), 3.0, 3.0, cv::INTER_CUBIC);
    cv::cvtColor(upscaled, gray, cv::COLOR_BGR2GRAY);
    cv::threshold(gray, thresh, 150, 255, cv::THRESH_BINARY);
    cv::imwrite("crop_ocr_input.png", thresh);

    // Run Tesseract — digits and colons only, single line mode
    system("C:\\Tesseract\\tesseract.exe crop_ocr_input.png crop_ocr_output --psm 7 -c tessedit_char_whitelist=0123456789: quiet");

    std::ifstream file("crop_ocr_output.txt");
    if (!file.is_open()) {
        std::cerr << "  [ERROR] Could not read OCR output\n";
        return;
    }
    std::string text((std::istreambuf_iterator<char>(file)),
                      std::istreambuf_iterator<char>());
    file.close();

    std::cout << "  OCR result : [" << text << "]\n";
    std::cout << "  Check full_preview.png to see the red box placement\n";
    std::cout << "  Check crop_ocr_input.png to see what Tesseract sees\n";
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

    std::vector<Template> templates = {
        { "base_icon",       "S2bases/base_icon24.png",       0.60 },
        { "base_icon2",      "S2bases/base_icon2.png",      0.60 },
        { "base_icon18fire", "S2bases/base_icon18fire.png", 0.60 },
        { "base_icon30fire", "S2bases/base_icon30.png",     0.60 },
        { "attack_button2",   "Gen/attack_button.png",       0.75 },
        { "march_button",    "Gen/march_button2.png",       0.80 },
    };

    // Color for each template box
    std::vector<cv::Scalar> colors = {
        cv::Scalar(0, 255, 0),    // green      - base_icon
        cv::Scalar(0, 200, 0),    // dark green - base_icon2
        cv::Scalar(0, 0, 255),    // red        - attack_button
        cv::Scalar(255, 0, 0),    // blue       - march_button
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
            cv::Rect matchRect(pos.x, pos.y, tmpl.cols, tmpl.rows);
            cv::rectangle(display, matchRect, colors[i % colors.size()], 3);

            cv::Point center(pos.x + tmpl.cols / 2, pos.y + tmpl.rows / 2);
            cv::circle(display, center, 8, colors[i % colors.size()], -1);

            cv::putText(display, templates[i].name,
                cv::Point(pos.x, pos.y - 5),
                cv::FONT_HERSHEY_SIMPLEX, 0.7, colors[i % colors.size()], 2);
        }
    }

    // Save annotated result
    cv::imwrite("test_result.png", display);
    std::cout << "\nAnnotated screenshot saved to test_result.png\n";
    std::cout << "Green  = base_icon\n";
    std::cout << "Red    = attack_button\n";
    std::cout << "Blue   = march_button\n";

    // Threshold sweep for base_icon30
    std::cout << "\n=== Threshold Sweep for base_icon30fire ===\n";
    cv::Mat baseIcon = cv::imread("S2bases/base_icon30.png");
    if (!baseIcon.empty()) {
        cv::Mat result;
        cv::matchTemplate(screen, baseIcon, result, cv::TM_CCOEFF_NORMED);
        double minVal, maxVal;
        cv::Point maxLoc;
        cv::minMaxLoc(result, &minVal, &maxVal, nullptr, &maxLoc);
        std::cout << "  Best score: " << maxVal << " at (" << maxLoc.x << ", " << maxLoc.y << ")\n";
        std::cout << "  Would match at thresholds: ";
        for (double t : {0.90, 0.85, 0.80, 0.75, 0.70, 0.65, 0.60, 0.55, 0.50})
            if (maxVal >= t) std::cout << t << " ";
        std::cout << "\n";
    }

    // -------------------------------------------------------
    // Crop Region Test — navigate to march screen first,
    // then run this to find the right timer coords.
    // Tweak x, y, w, h until OCR reads the timer correctly.
    // -------------------------------------------------------
    testCropRegion(screen, 110, 400, 150, 40);

    return 0;
}