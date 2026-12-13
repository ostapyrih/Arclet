#pragma once
struct Tile { unsigned char x, y; };
struct Board { unsigned short row[8]; };
struct Scene { Board board; Tile cursor[32]; };
struct Move { Tile to; unsigned char paint; };
