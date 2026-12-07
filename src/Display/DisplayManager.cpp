
#include <Arduino.h>
#include <U8g2lib.h>
#include <stdio.h>
#include <stdint.h>

#include "DisplayManager.h"

bool manuallyBlocked = false;

namespace
{
    constexpr uint8_t OLED_SCL = 22;
    constexpr uint8_t OLED_SDA = 21;

    U8G2_SH1107_SEEED_128X128_1_HW_I2C oled(
        U8G2_R0,
        U8X8_PIN_NONE,
        OLED_SCL,
        OLED_SDA
    );

    bool currentDirectionRight = false;
    uint32_t currentNodeId = 0;
    bool normalScreenActive = false;

    void updateScreen()
    {
        oled.firstPage();

        do
        {
            char nodeText[16];

            snprintf(
                nodeText,
                sizeof(nodeText),
                "ID: %lu",
                (unsigned long)currentNodeId
            );

            oled.setFont(u8g2_font_5x8_tf);
            oled.drawStr(0, 10, nodeText);

            oled.setFont(u8g2_font_ncenB14_tr);
            oled.drawStr(23, 42, "UTGANG:");

            oled.drawHLine(28, 78, 72);

            if (currentDirectionRight)
            {
                oled.drawLine(100, 78, 86, 65);
                oled.drawLine(100, 78, 86, 91);
            }
            else
            {
                oled.drawLine(28, 78, 42, 65);
                oled.drawLine(28, 78, 42, 91);
            }

        } while (oled.nextPage());
    }

    void updateStartupScreen()
    {
        char nodeText[16];

        snprintf(
            nodeText,
            sizeof(nodeText),
            "%lu",
            (unsigned long)currentNodeId
        );

        oled.firstPage();

        do
        {
            oled.setFont(u8g2_font_ncenB14_tr);
            oled.drawStr(0, 45, "NODKNAPP");

            int textWidth = oled.getStrWidth(nodeText);
            int x = (128 - textWidth) / 2;

            oled.drawStr(x, 70, nodeText);

        } while (oled.nextPage());
    }
}

void displayInitialize()
{
    oled.begin();
}

void beginDisplay()
{
    oled.begin();
    updateStartupScreen();
}

void displayShowNodeId(uint32_t nodeId)
{
    currentNodeId = nodeId;
    normalScreenActive = false;

    updateStartupScreen();
}

void displayShowNormalScreen()
{
    normalScreenActive = true;

    if (!manuallyBlocked) {
        updateScreen();
    }
}

void displaySetDirection(bool directionRight)
{
    currentDirectionRight = directionRight;

    if (normalScreenActive && !manuallyBlocked) {
        updateScreen();
    }
}

void displaySetNodeNumber(uint32_t nodeId)
{
    currentNodeId = nodeId;

    if (normalScreenActive && !manuallyBlocked) {
        updateScreen();
    }
}

void displayShowBlocked()
{
    manuallyBlocked = true;

    oled.firstPage();
    do {
        oled.setFont(u8g2_font_ncenB14_tr);
        oled.drawStr(0, 72, "BLOCKERAD");
    } while (oled.nextPage());
}

void displaySetBlocked(bool blocked)
{
    manuallyBlocked = blocked;

    if (manuallyBlocked) {
        displayShowBlocked();
    } else if (normalScreenActive) {
        updateScreen();
    }
}