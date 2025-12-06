#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>
#include <mysql/mysql.h>    // located in /usr/include/mysql/mysql.h
#include <unistd.h>
#include <signal.h>
#include <assert.h>
#include <fcntl.h>
#include <errno.h>
#include <dirent.h>
#include <sys/wait.h>
#include <signal.h>
#include <sys/stat.h>       // for mkdir
#include <sys/statvfs.h>    // for disk and file usage stats

#include <sys/mman.h>
#define SHM_NAME "/dc_shared_config"

// Define color escape codes for printf()
#define KNRM  "\x1B[0m"
#define KRED  "\x1B[31m"
#define KGRN  "\x1B[32m"
#define KYEL  "\x1B[33m"
#define KBLU  "\x1B[34m"
#define KMAG  "\x1B[35m"
#define KCYN  "\x1B[36m"
#define KWHT  "\x1B[37m"

// Global Variables to configure Machines
const char *g_version = "5.5.3";  // now works with 22.04 and new MySQL library, fixed SET @Line with error msgs

typedef struct {
    int g_mod;
    char *g_market[10];
    char g_confile[100];
    char g_record_dir[100];
    char g_arch_dir[100];
    char g_mount[100];
    char g_preset[20];
    char g_size[10];
    int g_show_cmd;
    int g_Backup;
    char Station1[30];
    char Station2[30];
    char Station3[30];
    char Station4[30];
} GlobalParams;

GlobalParams *global;

int g_mod = 20;   // 60 for 32 minute overlapped by 2 min segments, 10 for 7 minute overlapped by 1 minute segments debug, 20 for 10 min overlapped by 2 minutes
char g_market[10] = "1";    //1 for Denver, 2 for OSU
char g_confile[100] = "/home/henry/dvb_channel_Den.conf";   //Channel configuration file
char g_record_dir[100] = "./Videos";              //Directory used by ffmpeg for recording
//Archive directory for finished recordings /mnt/UUID or /media/henry/Videos
char g_arch_dir[100] = "/mnt/Videos";  // archive directory
char g_server[100] = "192.168.50.2"; // IP like "192.168.0.8" or "localhost" for local database
char g_user[40] = "henry";       // Often "henry" or "root"
char g_password[40] = "DropInn#12"; // password for DB user, set me first //
char *g_database = "mysql";
char g_mount[100] = "none";   // mount point on frontend server used to access archive dir on recording machine
char g_preset[20] = "superfast";    // ffmpeg x264 preset that controls quality and size of mp4 vs processing time
char g_size[10] = "25M";
int g_show_cmd = 0;
int g_Backup = 0;  // 0 for dc.SRT21 or 1 for dc.SRT21b
char Station1[30] = "1";
char Station2[30] = "2";
char Station3[30] = "3";
char Station4[30] = "4";
// End Global configs


//TODO: add #define DEBUG, #ifdef DEBUG - CODE - #endif
int g_station_count = 0; //is set by number of stations to record
char g_delete_date[200]; //used for deleting old files
char g_hostname[100] = "codentv2a"; //contains the hostname of the device

void init_shared_memory() {
    int shm_fd = shm_open(SHM_NAME, O_CREAT | O_RDWR, 0666);
    if (shm_fd == -1) {
        perror("shm_open");
        exit(EXIT_FAILURE);
    }

    if (ftruncate(shm_fd, sizeof(GlobalParams)) == -1) {
        perror("ftruncate");
        exit(EXIT_FAILURE);
    }

    global = mmap(NULL, sizeof(GlobalParams), PROT_READ | PROT_WRITE, MAP_SHARED, shm_fd, 0);
    if (global == MAP_FAILED) {
        perror("mmap");
        exit(EXIT_FAILURE);
    }

    global->g_mod = 20;
    strcpy(global->g_market, "1");
    strcpy(global->g_confile, "/home/henry/dvb_channel_Den.conf");
    strcpy(global->g_record_dir, "./Videos");
    strcpy(global->g_arch_dir, "/mnt/Videos");
    strcpy(global->g_mount, "none");
    strcpy(global->g_preset, "superfast");
    strcpy(global->g_size, "25M");
    global->g_show_cmd = 0;
    global->g_Backup = 0;
    strcpy(global->Station1, "KCEC");
    strcpy(global->Station2, "KMGH");
    strcpy(global->Station3, "KTVD");
    strcpy(global->Station4, "KWGN");
}



//method to test if curly brackets and their contents are removed from a string, including once-nested brackets
void test_brackets()
{
    //variables used by main.c
    int index = 0; //index for char of string
    int n; // size of output string
    char set_arg[3000]; //array for output string
    char *line = NULL; //pointer for input string

    //additional test variables
    char *line_correct; //pointer for answer key string

    //change these values to test other strings
    line = "Hello World{formatting}{}! Thi{nested for{matti}ng}s is an exam{format}ple string\n";
    line_correct = "Hello World! This is an example string";


    //-----the following lines can copy straight to/from main.c-----


    // write whole Line# text into set_arg
    set_arg[0] = '\0';
    n = 0;  //start at beginning of set_arg
    while(line[index] != '\n' && line[index] != '\r')   // While not end of the final CC line
        {
        if(line[index] == '\\' && line[index + 1] == 'N')   // reached an end of CC line marker \N
            {
            index = index + 2;  // jump to char after "\N:
            break;
            }
        set_arg[n] = line[index];       // not at end of CC Line# text, add a char to set_arg
        index++;
        n++;
        while(line[index] == '{')      // '{' found in middle of CC line skip until '}'
            {
            index++; //move past start bracket
            while(line[index] != '}' && line[index] != '\n' && line[index] != '\r')
                {
                while(line[index] == '{')      // deals with case of nested input within curly braces (temp fix)
                    {
                    index++; //move past start bracket
                    while(line[index] != '}' && line[index] != '\n' && line[index] != '\r') //if a nested curly brace is found, close it first
                        {
                        index++;
                        };

                    index++;
                    }
                index++;
                };
            //printf("found closing } : %s\n", &line[index]);
            index++;      // end } found move 1 char past it
            }
        }
    set_arg[n] = '\0';      // set_arg needs string terminator: \0


    //-----end of lines straight from main.c-----


    if(strcmp(line_correct, set_arg) == 0)
        {
        printf(KGRN "test_brackets() success!\n" KNRM);
        }
    else
        {
        printf(KRED "test_brackets() failure. Printing lines for reference:\n" KNRM);
        printf("Input : %s", line);
        printf("Answer: %s\n", line_correct);
        printf("Output: %s\n", set_arg);
        }

    return;
}



//method to test if curly brackets and their contents are removed from a string, including any number of nested brackets
void test_brackets_plus()
{
    //variables used by main.c
    int index = 0; //index for char of string
    int n; // size of output string
    char set_arg[3000]; //array for output string
    char *line = NULL; //pointer for input string

    //additional test variables
    char *line_correct; //pointer for answer key string

    //change these values to test other strings
    line = "Hello World{formatting}{{}{{more nests}}}! Thi{nested for{ma{tti}n}g}s is an {     }exam{format}ple string\n";
    line_correct = "Hello World! This is an example string";


    //-----the following lines can copy straight to/from main.c-----


    // write whole Line# text into set_arg
    set_arg[0] = '\0';
    n = 0;  //start at beginning of set_arg
    while(line[index] != '\n' && line[index] != '\r')   // While not end of the final CC line
        {
        if(line[index] == '\\' && line[index + 1] == 'N')   // reached an end of CC line marker \N
            {
            index = index + 2;  // jump to char after "\N:
            break;
            }
        set_arg[n] = line[index];       // not at end of CC Line# text, add a char to set_arg
        index++;
        n++;
        while(line[index] == '{')      // '{' found in middle of CC line skip until '}'
            {
            index++; //move past start bracket
            int bracket_count = 1; //counts open bracket pairs. we have one so far
            while(bracket_count > 0) //exits once all bracket pairs are closed
                {
                if(line[index] == '}') //found an ending bracket, reduce number of open bracket pairs
                    {
                    bracket_count--;
                    }
                else if(line[index] == '{') //found a starting bracket, increase number of open bracket pairs
                    {
                    bracket_count++;
                    }
                else if(line[index] == '\n' || line[index] == '\r') //reached end of line erroneously. break loop
                    {
                    break;
                    }
                //else do nothing since we bypass any regular character inside brackets

                index++; //always increment index
                }
            }
        }
    set_arg[n] = '\0';      // set_arg needs string terminator: \0


    //-----end of lines straight from main.c-----


    if(strcmp(line_correct, set_arg) == 0)
        {
        printf(KGRN "test_brackets_plus() success!\n" KNRM);
        }
    else
        {
        printf(KRED "test_brackets_plus() failure. Printing lines for reference:\n" KNRM);
        printf("Input : %s", line);
        printf("Answer: %s\n", line_correct);
        printf("Output: %s\n", set_arg);
        }

    return;
}



//method to test if curly brackets and their contents are removed from a string, including any number of nested brackets
void test_ffprobe()
{
    //variables used by main.c
    char *adapter;
    char g_confile[100] = "/home/henry/dvb_channel_Den.conf";   //Channel configuration file
    char *str_station;

    //additional test variables

    //change these values to test other adapters and stations
    adapter = "0";
    str_station = "KTVD-HD";

    pid_t pid_adapter = fork();

    if (pid_adapter == -1)
        {
        perror("fork failed");
        return;
        }
    else if (pid_adapter == 0)
        {  // Child process records station
        //freopen("/dev/null", "w", stdout);
        //freopen("/dev/null", "w", stderr);

        //set adapter hardware to record a certain station frequency if it is free
        if(execlp("dvbv5-zap", "dvbv5-zap", "-a", adapter,"-c", g_confile, str_station, "-r", (char *)0) < 0)
            {
            printf(KRED "test_ffprobe() failure, execlp failed to initialize dvbv5 program%s.\n" KNRM, adapter);
            }
        exit(EXIT_FAILURE); //if child arrives here somehow, end it
        }
    else
        {  // Parent process continues running
        sleep(1); //wait for child to initialize adapter

        const char *cmd = "ffprobe /dev/dvb/adapter0/dvr0 2> test_ffprobe.log";

        // run ffprobe command in system terminal
        int status = system(cmd);

        if (status == -1) {
            perror("test_ffprobe() failure, system failed");
            return;
        }

        kill(-pid_adapter, SIGTERM);     // ask child to stop nicely if it is still running

        // open the log file for reading
        FILE *log = fopen("test_ffprobe.log", "r");
        if (!log) {
            perror("test_ffprobe() failure, opening log file failed");
            return;
        }

        char line[500];
        int found_input = 0;

        while (fgets(line, sizeof(line), log) != NULL)
            {
            // check for "Invalid Argument" - bad thing
            if (strstr(line, "Invalid Argument"))
                {
                printf(KRED "test_ffprobe() failure, ffprobe adapter path invalid.\n" KNRM);
                break;  // Stop after printing this line
                }
            // check for "Device or resource busy" - not a bad thing
            if (strstr(line, "Device or resource busy"))
                {
                printf(KGRN "test_ffprobe() success, but adapter is busy. try another one.\n" KNRM);
                break;  // Stop after printing this line
                }

            // check if "Input" is found - good thing
            if (strstr(line, "Input"))
                {
                found_input = 1;
                }

            // if "Input" was found, keep printing the rest of the file
            if (found_input)
                {
                printf("%s", line);
                }
            }

        fclose(log);
        if(found_input)
            {
            printf(KGRN "test_ffprobe() success! See above info.\n" KNRM);
            }
        }
    return;
}

// Set Global Variables while Main is running
int check_TV_Config()
    {
    MYSQL *conn;
    MYSQL_RES *result;
    MYSQL_ROW row;
    int num_fields;
    int num_rows;
    int index = 0;
    int updated = 0;

    // Connect to database, if connection fails exit with fail so load process will restart
    conn = mysql_init(NULL);
    if (!mysql_real_connect(conn, g_server, g_user, g_password, g_database, 0, NULL, 0))
        {
        printf(KRED "check_TV_config failed, could not connect to database: %s\n" KNRM, mysql_error(conn));
        sleep(5);
        exit(EXIT_FAILURE);
        }

    if (mysql_query(conn, "CALL dc.Get_TV_Config()")) // call data from TV Config for global variables
        {
        printf(KRED "check_TV_config failed, could not query database: %s\n" KNRM, mysql_error(conn));
        //send_error("no_station", "dc.Get_TV_Config failed in check_TV_Config");
        }

    result = mysql_store_result(conn); // Rertrieve Select Query Data
    //num_fields = mysql_num_fields(result);
    num_rows = mysql_num_rows(result);
    row = mysql_fetch_row(result);
    while (0 != strcmp(row[0],"codentv2a") && num_rows > index) // Find codentv2a row
        {
        index += 1;
        row = mysql_fetch_row(result);
        }

    if (0 != strcmp(row[0],"codentv2a")) // Check if there is a variable row to compare with
        {
        printf("01\n");
        return 0;
        }
    else // Compare with each variable to see if anything needs updating
        {

        }

    if (updated == 0) // Check if there has been a variable update
        {
        printf("02\n");
        return 0;
        }
    else
        {
        printf("1\n");
        return 1;
        }
    }

void test_system_time()
    {
    char time_str[30];
    time_t t = time(NULL);
    struct tm tm = *localtime(&t);
    strftime(time_str, sizeof(time_str), "%Y-%m-%d %H:%M:%S", &tm);
    printf("%s\n", time_str);
    return;
    }

void test_time_comparison()
    {
    char instruction_time_str[30];
    time_t sys_t, inst_t;
    struct tm tm = {0};

    sys_t = time(NULL);
    strcpy(instruction_time_str, "2025-04-21 16:24:27");
    strptime(instruction_time_str, "%Y-%m-%d %H:%M:%S", &tm);
    inst_t = mktime(&tm);
    // compare datetime with system time. if later, do nothing. if earlier, change vars
    if (sys_t > inst_t)
        {
        printf("Instruction Due for Execution\n");
        // execute instruction
        }
    else
        {
        printf("Instruction upcoming\n");
        }


    }

int test_instruction_reading()
    {
    printf("Instruction Due for Execution.\n");
    printf("Loading New Remote Configuration:\n"); //Copy all config values into global vars
    // execute instruction, by updating global vars and deleting instruction from config file

    int NEW_g_mod = g_mod;   // 60 for 32 minute overlapped by 2 min segments, 10 for 7 minute overlapped by 1 minute segments debug, 20 for 10 min overlapped by 2 minutes
    char NEW_g_market[10]; strcpy(NEW_g_market, g_market);    //1 for Denver, 2 for OSU
    char NEW_g_confile[100]; strcpy(NEW_g_confile, g_confile);   //Local channel configuration file
    char NEW_g_record_dir[100]; strcpy(NEW_g_record_dir, g_record_dir);              //Directory used by ffmpeg for recording
    //Archive directory for finished recordings /mnt/UUID or /media/henry/Videos
    char NEW_g_arch_dir[100]; strcpy(NEW_g_arch_dir, g_arch_dir);  // archive directory
    char NEW_g_mount[100]; strcpy(NEW_g_mount, g_mount);   // mount point on frontend server used to access archive dir on recording machine
    char NEW_g_preset[20]; strcpy(NEW_g_preset, g_preset);    // ffmpeg x264 preset that controls quality and size of mp4 vs processing time
    char NEW_g_size[10]; strcpy(NEW_g_size, g_size);
    int NEW_g_show_cmd = g_show_cmd;
    int NEW_g_Backup = g_Backup;  // 0 for dc.SRT21 or 1 for dc.SRT21b
    char NEW_Station1[30]; strcpy(NEW_Station1, Station1); // names for each of the 4 stations
    char NEW_Station2[30]; strcpy(NEW_Station2, Station2);
    char NEW_Station3[30]; strcpy(NEW_Station3, Station3);
    char NEW_Station4[30]; strcpy(NEW_Station4, Station4);

    // ignore g_version as it is constant



    int status = 0; //0 for success and no restart necessary

    if (g_mod != NEW_g_mod)
        {
        g_mod = NEW_g_mod;
        printf(KNRM "g_mod set to: %d\n", NEW_g_mod);
        printf(KNRM "New mod value will take effect on next recording cycle.\n");
        }

    if (strcmp(g_market, NEW_g_market))
        {
        strcpy(g_market, NEW_g_market);
        printf(KNRM "g_market set to: %s\n", NEW_g_market);
        printf(KNRM "Market value does not affect recordings yet.\n");
        }

    if (strcmp(g_confile, NEW_g_confile))
        {
        strcpy(g_confile, NEW_g_confile);
        printf(KNRM "g_confile set to: %s\n", NEW_g_confile);
        printf(KNRM "Backup Local Confile change will take effect if program is manually restarted.\n");
        }

    if (strcmp(g_record_dir, NEW_g_record_dir))
        {
        strcpy(g_record_dir, NEW_g_record_dir);
        printf(KNRM "g_record_dir set to: %s\n", NEW_g_record_dir);
        printf(KNRM "New recording directory indicated, restarting backend...\n");
        status = -1;
        }

    if (strcmp(g_arch_dir, NEW_g_arch_dir))
        {
        strcpy(g_arch_dir, NEW_g_arch_dir);
        printf(KNRM "g_arch_dir set to: %s\n", NEW_g_arch_dir);
        printf(KNRM "New archive directory indicated, restarting backend...\n");
        status = -1;
        }

    if (strcmp(g_mount, NEW_g_mount))
        {
        strcpy(g_mount, NEW_g_mount);
        printf(KNRM "g_mount set to: %s\n", NEW_g_mount);
        printf(KNRM "New frontend mount specified. No action necessary.\n");
        }

    if (strcmp(g_preset, NEW_g_preset))
        {
        strcpy(g_preset, NEW_g_preset);
        printf(KNRM "g_preset set to: %s\n", NEW_g_preset);
        printf(KNRM "New preset value will take effect on next recording cycle.\n");
        }

    if (strcmp(g_size, NEW_g_size))
        {
        strcpy(g_size, NEW_g_size);
        printf(KNRM "g_size set to: %s\n", NEW_g_size);
        printf(KNRM "New size value will take effect on next recording cycle.\n");
        }

    if (g_show_cmd != NEW_g_show_cmd)
        {
        g_show_cmd = NEW_g_show_cmd;
        printf(KNRM "g_show_cmd set to: %d\n", NEW_g_show_cmd);
        printf(KNRM "New show_cmd flag specified. No action necessary.\n");
        }

    if (g_Backup != NEW_g_Backup)
        {
        g_Backup = NEW_g_Backup;
        printf(KNRM "g_Backup set to: %d\n", NEW_g_Backup);
        printf(KNRM "New Backup flag specified. No action necessary.\n");
        }

    if (strcmp(Station1, NEW_Station1))
        {
        strcpy(Station1, NEW_Station1);
        printf(KNRM "Station1 set to: %s\n", NEW_Station1);
        printf(KNRM "New Station1 specified, restarting Station1...\n");
        status += 1;
        }

    if (strcmp(Station2, NEW_Station2))
        {
        strcpy(Station2, NEW_Station2);
        printf(KNRM "Station2 set to: %s\n", NEW_Station2);
        printf(KNRM "New Station2 specified, restarting Station2...\n");
        status += 10;
        }

    if (strcmp(Station3, NEW_Station3))
        {
        strcpy(Station3, NEW_Station3);
        printf(KNRM "Station3 set to: %s\n", NEW_Station3);
        printf(KNRM "New Station3 specified, restarting Station3...\n");
        status += 100;
        }

    if (strcmp(Station4, NEW_Station4))
        {
        strcpy(Station4, NEW_Station4);
        printf(KNRM "Station4 set to: %s\n", NEW_Station4);
        printf(KNRM "New Station4 specified, restarting Station4...\n");
        status += 1000;
        }

    return status; //success, reset things depending on status
    }

void test_shm()
    {
    pid_t PID_shm;
    PID_shm = fork();
    if (PID_shm == 0)
        {
        sleep(1);
        global->g_mod = 0;
        exit(EXIT_SUCCESS);
        }
    }

int main(int argc, char *argv[])
{
init_shared_memory();

printf(KNRM "OKSp25 Unit Tests %s\n", g_version);

printf("Running Unit Tests...\n");

//test_brackets();

//test_brackets_plus();

//test_ffprobe();

//check_TV_Config();

test_system_time();

test_time_comparison();

//printf(KBLU "%d\n",test_instruction_reading());

test_shm();
while(global->g_mod > 0)
    {
    printf("waiting...\n");
    sleep(1);
    }

munmap(global, sizeof(GlobalParams));
shm_unlink(SHM_NAME);

exit(EXIT_SUCCESS);
}

