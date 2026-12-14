
#ifndef DISPLAY_MANAGER_H
#define DISPLAY_MANAGER_H

#include <Arduino.h>



// main klass som funktion ger fakevärde för nod ooch riktining
void displayInitialize();

// Startar OLED-displayen
void beginDisplay();

// Visar riktning
// false = vänster
// true = höger
void displaySetDirection(bool directionRight);

void displaySetNodeNumber(uint32_t nodeId);

void displayShowNodeId(uint32_t nodeId);

void displayShowNormalScreen();

void displayShowBlocked();

void displaySetBlocked(bool blocked);

void displaySetNoExit(bool noExit);

#endif
