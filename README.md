## Overview 
TVbackend is a backend video capture and archiving system designed for automated recording and organization of over-the-air streams. It records four stations with each station being recorded in two channels with five minute overlaps to ensure data integrity. 

## User Manual
User Manual + exepectations: [Link](https://docs.google.com/document/d/110ZKS0jHaClHmNvyMkUIJ7ZfJVWi7iQUIQeuMlq9_MY/edit?tab=t.0#heading=h.h2h8lxfynxzd)

## How to Run TVBackend:
1. Make sure that your device has an entry/row in the `TVConfig` table in the MySQL database. (The device names are in the first column named `HostName`)

2. Open the CodeBlocks Project File named `dc5-5-3.cbp` (or a similar name`) in CodeBlocks to easily compile/build and run TVBackend.

3. In CodeBlocks you may need to set up the following Compiler and Linker Options by running the following commands in a terminal on your system:

* The following command will output the Compiler Options you may need to add in CodeBlocks, it will output something like: `-I/usr/include/mysql`
```bash
mysql_config --cflags
```
* The following command will output the Linker Options that you may need to add in CodeBlocks, it will output something like: `-L/usr/lib/x86_64-linux-gnu -lmysqlclient -lz  -lzstd -lssl -lcrypto -lresolv -lm`
```bash
mysql_config --libs
```

You will then copy and paste the outputs from the above commands into the Compiler Options and Linker Options in the Project Build Options inside of CodeBlocks. If you don't know how to do this, you can simply search online for how to add Compiler and Linker Options for CodeBlocks projects.

4. Some devices might need to have you add `#define _GNU_SOURCE` on the top/first line in `main.c` (above all other `#include` and/or `#define` lines), this is because some GNU/Linux systems need it to access specific GNU C Library (glibc) functions.

5. In CodeBlocks you will then be able to Compile/Build the project.

6. After compiling/building the project you then have 2 different modes to run it in, `Release` or `Debug`. When running in `Debug` mode you can set breakpoints and such like any other debugger.

### Additional Comments:
- Program should not have to be restarted unless during continued development. 
- Main.c no longer takes input from the commandline.
- Global variables are set from the MySQL database (specifically the `TVConfig` table). Initial setup uses previous configuration, if stored. If there is NOT an entry in the `TVConfig` table for your device (the device names are in the first column named `HostName`) then you will have to create an entry/row for your device. You can easily create another entry/row using MySQL Workbench.
- Local Config file is used as backup when the remote config fails or is empty.
- Parameters are controlled from the frontend by Admin, allowing remote alteration of station recording. See admin repo for details. ASU 2025 was working on this at that time.
- Station updates no longer require the whole program to restart

Link to potential future projects: [Link](https://github.com/hbremers/TVbackend/blob/Oklahoma_Spring_25/Future_Projects.md)


### Small tips regarding ffmpeg error logs:

Steps of finding ffmpeg errors(check the document called ffmpeg document in master spreadsheet of DigiClips for more detail):

The first step is to check the ffmpg.error.log file that appears, as you can determine where the error lies by looking at the output of ffmpg.
The second step is to check what error is reported in the terminal, as each signal corresponds to a specific error. For instance, signal9 indicates that the program has timed out and been killed by the system.
Step 3: Check if there is a signal in /dev/dvb/adapter0/dvr0, and use dvbv5-zap-a 0-c /home/henry/dvb_channel_Den.conf KUSA-HD-r in the terminal. Here, you can choose the station name by yourself. We use KUSA-HD and adapter0.
The third step is to check whether ffmpeg can open /dev/dvb/adapter0/dvr0 without stopping the terminal in the third step. Open the second terminal and enter timeout -s SIGINT -k 10 15 ffmpeg -loglevel info -y \
-probesize 5M -analyzeduration 5M \
-i /dev/dvb/adapter0/dvr0 \
-c:v copy -c:a copy -t 10 test.ts if it can exit actively and report an error, this means it can successfully open the dvr, but cannot read the data.


