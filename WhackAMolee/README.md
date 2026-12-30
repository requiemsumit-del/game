# Whack a Molee

A 30 second whack-a-mole game made with **C, HTML and CSS only** (no JavaScript).
A small web server written in C runs the game; your browser displays it.

## Folder layout
    server.c          game logic and web server (C)
    web/start.html    menu screen
    web/game.html     game board
    web/over.html     result screen
    web/style.css     all styling and animation
    run.bat           build and run on Windows
    run.sh            build and run on Linux / macOS
    Project_Report.docx

## Requirements
- A C compiler (GCC). On Windows install MinGW-w64 (for example through MSYS2).
- Any modern web browser.

## Run it
Extract the zip first, then open the `WhackAMolee` folder.

**Windows:** double-click `run.bat`. Or in a terminal:

    gcc -O2 -o whack.exe server.c -lws2_32
    whack.exe

**Linux / macOS:**

    sh run.sh

Then open http://localhost:8080 . Press Ctrl+C in the terminal to stop.
If port 8080 is busy, run `whack 9090` (Linux: `./whack 9090`) and open that port.

## How to play
1. Choose Easy (mole stays 3 s), Normal (2 s) or Hard (1 s).
2. Click the mole before it moves. Each hit gives 10 points.
3. Clicking an empty hole counts as a miss.
4. The high score is saved in `highscore.txt`.

## Troubleshooting
- "gcc is not recognized": install GCC and add it to PATH.
- "Missing web files": run the program from inside the project folder.
