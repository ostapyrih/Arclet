#include <Arduboy2.h>
#include <arclet/arclet.h>
#include <stddef.h>
#include "Draw.h"
#include "Interface.h"
#include "Game.h"
#include "Simulation.h"

Arduboy2Base arduboy;

uint8_t GetInput()
{
  uint8_t result = 0;
  
  if(arduboy.pressed(A_BUTTON))
  {
    result |= INPUT_A;  
  }
  if(arduboy.pressed(B_BUTTON))
  {
    result |= INPUT_B;  
  }
  if(arduboy.pressed(UP_BUTTON))
  {
    result |= INPUT_UP;  
  }
  if(arduboy.pressed(DOWN_BUTTON))
  {
    result |= INPUT_DOWN;  
  }
  if(arduboy.pressed(LEFT_BUTTON))
  {
    result |= INPUT_LEFT;  
  }
  if(arduboy.pressed(RIGHT_BUTTON))
  {
    result |= INPUT_RIGHT;  
  }

  return result;
}

void PutPixel(uint8_t x, uint8_t y, uint8_t colour)
{
  arduboy.drawPixel(x, y, colour);
}

/*
void DrawFilledRect(uint8_t x, uint8_t y, uint8_t w, uint8_t h, uint8_t colour)
{
  arduboy.fillRect(x, y, w, h, colour);
}

void DrawRect(uint8_t x, uint8_t y, uint8_t w, uint8_t h, uint8_t colour)
{
  arduboy.drawRect(x, y, w, h, colour);
}
*/

void DrawBitmap(const uint8_t* bmp, uint8_t x, uint8_t y, uint8_t w, uint8_t h)
{
  arduboy.drawBitmap(x, y, bmp, w, h, WHITE);
}

static constexpr char CitySave[] = "city-v1";
// Keep the little-endian save layout fixed across supported Arclet targets.
static_assert(sizeof(Building) == 4 && offsetof(GameState, buildings) == 602 &&
              sizeof(GameState) == 1124, "city-v1 layout changed");

bool SaveCity()
{
  return arc::saveWrite(CitySave, State);
}

bool LoadCity()
{
  GameState city;
  if (!arc::saveRead(CitySave, city) || city.terrainType >= NUM_TERRAIN_TYPES)
    return false;

  for (const Building &building : city.buildings)
  {
    if (building.type == BuildingType_None)
      continue;
    if (building.type > Rubble4x4)
      return false;
    const BuildingInfo *info = GetBuildingInfo(building.type);
    if (building.x + pgm_read_byte(&info->width) > MAP_WIDTH ||
        building.y + pgm_read_byte(&info->height) > MAP_HEIGHT)
      return false;
  }

  State = city;
  return true;
}

uint8_t* GetPowerGrid()
{
  return arduboy.getBuffer();
}

void setup()
{
  arduboy.boot();
  arduboy.setFrameRate(25);

  InitGame();
}

void loop()
{
  if(arduboy.nextFrame())
  {
    TickGame();
    arduboy.display(false);
  }
}

