#define _GNU_SOURCE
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
#include <sys/stat.h>       // for mkdir
#include <sys/statvfs.h>    // for disk and file usage stats

// for shared memory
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

#define BACKUP_STATION_1 "KCEC"
#define BACKUP_STATION_2 "KMGH"
#define BACKUP_STATION_3 "KTVD"
#define BACKUP_STATION_4 "KWGN"

// Global Variables to configure Machines
const char *g_version = "5.5.3";  // now works with 22.04 and new MySQL library, fixed SET @Line with error msgs

typedef struct {
int g_mod;   // 60 for 32 minute segments, 10 for 7 minute segments, 20 for 12 min segments. All of these have 2 minutes of overlap for the segments
char g_market[10];    //1 for Denver, 2 for OSU
char g_confile[100];   //Local channel configuration file
char g_record_dir[100];    //Directory used by ffmpeg for recording
//Archive directory for finished recordings /mnt/UUID or /media/henry/Videos
char g_arch_dir[100];  // archive directory
char g_mount[100];   // mount point on frontend server used to access archive dir on recording machine
char g_preset[20];    // ffmpeg x264 preset that controls quality and size of mp4 vs processing time
char g_size[10];
int g_show_cmd;
int g_Backup;  // 0 for dc.SRT21 or 1 for dc.SRT21b
char Station1[30]; // names for each of the 4 stations
char Station2[30];
char Station3[30];
char Station4[30];

//TODO: add #define DEBUG, #ifdef DEBUG - CODE - #endif
int g_station_count; // is set by number of stations to record
char g_delete_date[200]; // used for deleting old files
char g_hostname[100]; // contains the hostname of the device, ex. "codentv2a"

int config_has_not_changed; //indicates to main whether or not to execute restart terminator
int terminator_loading; //indicates to main whether to wait for the terminator to finish
int skip_prompts; //flag to skip all cmd-input prompts occurring in mainprocess that could stall program
} GlobalParams;

GlobalParams *global;

//The following 4 lines are NO LONGER STORED IN THE DATABASE
char g_server[100] = "192.168.50.2"; // IP like "192.168.0.8" or "localhost" for local database
char g_user[40] = "henry";       // Often "henry" or "root"
char g_password[40] = "DropInn#12"; // password for DB user, set me first //
char *g_database = "mysql";
//End of database removal. The remaining variables are still in the database

pid_t PID_dvr0;     // Child Process IDs started by main() Parent
pid_t PID_rec0;
pid_t PID_dvr1;
pid_t PID_rec1;
pid_t PID_dvr2;
pid_t PID_rec2;
pid_t PID_dvr3;
pid_t PID_rec3;
pid_t PID_dvr4;
pid_t PID_rec4;
pid_t PID_dvr5;
pid_t PID_rec5;
pid_t PID_dvr6;
pid_t PID_rec6;
pid_t PID_dvr7;
pid_t PID_rec7;

pid_t PID_man;
pid_t PID_load;
pid_t PID_arc;
// end of global parameters

// sets up shared memory locations and initializes with values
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

    global->g_mod = 20;   // 60 for 32 minute overlapped by 2 min segments, 10 for 7 minute overlapped by 1 minute segments debug, 20 for 10 min overlapped by 2 minutes
    strcpy(global->g_market, "1");    //1 for Denver, 2 for OSU
    strcpy(global->g_confile, "/home/henry/dvb_channel_Den.conf");   //Local channel configuration file
    strcpy(global->g_record_dir, "./Videos");           //Directory used by ffmpeg for recording
    strcpy(global->g_arch_dir, "/mnt/Videos");  // archive directory
    strcpy(global->g_mount, "none");   // mount point on frontend server used to access archive dir on recording machine
    strcpy(global->g_preset, "superfast");    // ffmpeg x264 preset that controls quality and size of mp4 vs processing time
    strcpy(global->g_size, "25M");
    global->g_show_cmd = 0;
    global->g_Backup = 0;  // 0 for dc.SRT21 or 1 for dc.SRT21b
    memset(global->Station1, 0, sizeof(global->Station1)); // names for each of the 4 stations
    memset(global->Station2, 0, sizeof(global->Station2));
    memset(global->Station3, 0, sizeof(global->Station3));
    memset(global->Station4, 0, sizeof(global->Station4));

    global->g_station_count = 0; // is set by number of stations to record
    memset(global->g_delete_date, 0, sizeof(global->g_delete_date)); // used for deleting old files
    memset(global->g_hostname, 0, sizeof(global->g_hostname)); // contains the hostname of the device, ex. "codentv2a"

    global->config_has_not_changed = 0; //indicates to main whether or not to execute restart terminator
    global->terminator_loading = 0; //indicates to main whether to wait for the terminator to finish
    global->skip_prompts = 0; //flag to skip all cmd-input prompts occurring in mainprocess that could stall program
}

// This function sends errors, line by line to the database for later searching
int send_error(char *station_name, char *str_error /*, char *line_number, char *severity*/)
{
MYSQL *conn;
char set_arg[200];
//char esc_set_arg[401]; (length of set_arg) *2 + 1

char set_host_arg[200];

char date_time_str[80];      //19 + enough space for trailing '/n' and '/0', but compiler warning if not 79 or more
time_t t = time(NULL);
struct tm tm = *localtime(&t);

char *line_number; //line number is currently not passed as an argument, so it is given a dummy value
line_number = "0";

char *severity; //severity is currently not passed as an argument, so it is given a dummy value
severity = "Low";

sprintf(date_time_str, "%d-%.2d-%.2d %.2d:%.2d:%.2d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);

// Connect to database, if connection fails exit with fail
conn = mysql_init(NULL);
if (!mysql_real_connect(conn, g_server, g_user, g_password, g_database, 0, NULL, 0))
    {
    fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
    sleep(5);
    exit(EXIT_FAILURE);
    }

if (mysql_query(conn, "SET NAMES 'utf8'")) // set argument so MySQL knows client sending utf8 chars
    {
    fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
    //exit(EXIT_FAILURE);
    }

//memset(&set_arg[0], '\0', 100);
strcpy(set_arg, "SET @Err_Date_Time = '");
strcat(set_arg, date_time_str);
strcat(set_arg, "'");
if (mysql_query(conn, set_arg))      // set argument
    {
    fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
    //exit(EXIT_FAILURE);
    }
//printf("--------%s %s %s %s\n", date_time_str, global->g_hostname, station_name, str_error);
//printf("Hostname: %s\n", global->g_hostname);
//memset(&set_host_arg[0], '\0', 200);
strcpy(set_host_arg, "SET @Err_Host = '");
strcat(set_host_arg, global->g_hostname);
strcat(set_host_arg, "'");
if (mysql_query(conn, set_host_arg))      // set argument
    {
    fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
    //exit(EXIT_FAILURE);
    }

    //memset(&set_arg[0], '\0', 100);
strcpy(set_arg, "SET @Err_Station = '");
strcat(set_arg, station_name);
strcat(set_arg, "'");
if (mysql_query(conn, set_arg))      // set argument
    {
    fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
    //exit(EXIT_FAILURE);
    }

strcpy(set_arg, "SET @Err_Error = '");
strcat(set_arg, str_error);
strcat(set_arg, "'");
if (mysql_query(conn, set_arg))      // set argument
    {
    fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
    //exit(EXIT_FAILURE);
    }

    //Error LineNumber
strcpy(set_arg, "SET @Err_Line_Number = '"); //extra field to match the SQL database procedure variables
strcat(set_arg, line_number);
strcat(set_arg, "'");
if (mysql_query(conn, set_arg))      // set argument
    {
    fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
    //exit(EXIT_FAILURE);
    }

    //Error Severity
strcpy(set_arg, "SET @Err_Severity = '"); //extra field to match the SQL database procedure variables
strcat(set_arg, severity);
strcat(set_arg, "'");
if (mysql_query(conn, set_arg))      // set argument
    {
    fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
    //exit(EXIT_FAILURE);
    }

//memset(&set_arg[0], '\0', 100);

//esc_set_arg[0] = '\0';
//mysql_real_escape_string(conn, esc_set_arg, set_arg, strlen(set_arg));
//printf("esc_set_arg: %s\n", esc_set_arg);


if (mysql_query(conn, "CALL dc.Insert_Err(@Err_Date_Time, @Err_Host, @Err_Station, @Err_Error, @Err_Line_Number, @Err_Severity)"))
    {
    fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
    }

mysql_close(conn);

return 0;

//exit(EXIT_SUCCESS);
}   //end

void pr_exit(int status)    // process exit status report
    {
    if(WIFEXITED(status))
        {
        printf(KNRM "Normal termination, exit status = %d\n", WEXITSTATUS(status));
        }
    else if(WIFSIGNALED(status))
        {
        printf(KRED "Abnormal termination, signal# = %d\n" KNRM, WTERMSIG(status));
        }
    else if(WIFSTOPPED(status))
        {
        printf(KNRM "Child stopped, signal# = %d\n", WSTOPSIG(status));
        }
    }

void clean_up(pid_t pid, char *process)
    {
    int status;
    printf(KNRM "Clean Up: %s, pid: %ld\n", process, (long)pid);

    // rec is dependent on dvr, so kill rec 1st
    kill(-pid, SIGTERM);     // Ask child rec0 to stop nicely
    sleep(2);
    kill(-pid, SIGKILL);     // Tell child rec0 to stop

    if(waitpid(pid, &status, WNOHANG) != pid)
        {
        perror("waitpid error");
        }
    else
        {
        printf(KNRM "%s: ", process);
        pr_exit(status);
        }
    }

static void termination_handler(int signum)
    {
    printf(KNRM "Termination_handler received signum: %d\n", signum);
    // Atleast one station is running and needs to be cleaned up
    //printf("Termination Handler - rec0\n");
    clean_up(PID_rec0, "rec0");
    //printf("Termination Handler - dvr0\n");
    clean_up(PID_dvr0, "dvr0");
    //printf("Termination Handler - rec1\n");
    clean_up(PID_rec1, "rec1");
    //printf("Termination Handler - dvr1\n");
    clean_up(PID_dvr1, "dvr1");

    if(global->g_station_count > 1)     // At least 2 stations running
        {
        //printf("Termination Handler - rec0\n");
        clean_up(PID_rec2, "rec2");
        //printf("Termination Handler - dvr0\n");
        clean_up(PID_dvr2, "dvr2");
        //printf("Termination Handler - rec1\n");
        clean_up(PID_rec3, "rec3");
        //printf("Termination Handler - dvr1\n");
        clean_up(PID_dvr3, "dvr3");
        }

    if(global->g_station_count > 2)     // At least 3 stations running
        {
        //printf("Termination Handler - rec0\n");
        clean_up(PID_rec4, "rec4");
        //printf("Termination Handler - dvr0\n");
        clean_up(PID_dvr4, "dvr4");
        //printf("Termination Handler - rec1\n");
        clean_up(PID_rec5, "rec5");
        //printf("Termination Handler - dvr1\n");
        clean_up(PID_dvr5, "dvr5");
        }

    if(global->g_station_count > 3)     // if 4 stations are being recorded
        {
        //printf("Termination Handler - rec0\n");
        clean_up(PID_rec6, "rec6");
        //printf("Termination Handler - dvr0\n");
        clean_up(PID_dvr6, "dvr6");
        //printf("Termination Handler - rec1\n");
        clean_up(PID_rec7, "rec7");
        //printf("Termination Handler - dvr1\n");
        clean_up(PID_dvr7, "dvr7");
        }

    clean_up(PID_arc, "archive maintence");
    clean_up(PID_man, "manage TVconfig");
    // WARNING: Program crashes if load cleanup isn't done last !!!
    //  ("Termination Handler - load\n");
    clean_up(PID_load, "load");

    munmap(global, sizeof(GlobalParams));
    shm_unlink(SHM_NAME);

    exit(EXIT_SUCCESS);
    }


// This function sends the .ass file, line by line to the database for later searching
// Now using .ass file, but still sending the same info to DB that is in an .srt
int send_ass(char *ass_file, char *station_name, char *mount_name, char *create_at, char *finish_at)
{
char error_str[200];
MYSQL *conn;
FILE *stream;
char *line = NULL;
size_t len = 0;
ssize_t read;
char set_arg[3000];     //was 2030
char esc_set_arg[6001];  // (length of set_arg) *2 + 1, was 4061
char set_host_arg[200];
char Six_frames[2030] = {'\0'}; // Initialize 1st element empty string
char Six_frames1[2030] = {'\0'};
char error_string[1024] = {'\0'}; // Initialize 1st element empty string
int cc_num = 0;
int comma_count = 0;

char str_start[12];     // the first 10 characters in a line from .ass file
size_t index = 33;         // line[index] =33 where styles start
size_t n = 0;         // set_arg[n] where a line char is
int line_num = 1;           // Srt Line#
char buffer[12];        // to use with snprintf to convert cc_num int into a string

char prev_line2[70];
prev_line2[0] = '\0';
char prev_line3[70];
prev_line3[0] = '\0';
char prev_line4[70];
prev_line4[0] = '\0';
int scroll = 0;

//printf("--------%s %s %s\n", ass_file, station_name, mount_name);
// Connect to database, if connection fails exit with fail so load process will restart
conn = mysql_init(NULL);
if (!mysql_real_connect(conn, g_server, g_user, g_password, g_database, 0, NULL, 0))
    {
    fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
    sleep(5);
    exit(EXIT_FAILURE);
    }

if (mysql_query(conn, "SET NAMES 'utf8'")) // set argument so MySQL server knows client sending utf8 chars
    {
    fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
    send_error(station_name, "SET NAMES failed in send_ass");
    }

//memset(&set_arg[0], '\0', 100);
strcpy(set_arg, "SET @Market = ");
strcat(set_arg, global->g_market);
if (mysql_query(conn, set_arg))      // set argument
    {
    fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
    send_error(station_name, "SET @Market failed in send_ass");
    }

//memset(&set_arg[0], '\0', 100);
strcpy(set_arg, "SET @Channel_Name = '");
strcat(set_arg, station_name);
strcat(set_arg, "'");
if (mysql_query(conn, set_arg))      // set argument
    {
    fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
    send_error(station_name, "SET @Channel_Name failed in send_ass");
    }

//printf("Hostname: %s\n", g_hostname);
//memset(&set_host_arg[0], '\0', 1124);

strcpy(set_host_arg, "SET @Host_Name = '");
strcat(set_host_arg, global->g_hostname);
strcat(set_host_arg, "'");
if (mysql_query(conn, set_host_arg))      // set argument
    {
    fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
    send_error(station_name, "SET @Host_Name failed in send_ass");
    }

 // Find Channel_Id for Channel_Name
 if (mysql_query(conn, "CALL dc.get_channel_id(@Market, @Channel_Name, @Host_Name, @Channel_Id)"))
    {
    strncpy(error_str, mysql_error(conn), 198);
    send_error(station_name, error_str);
    fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
    send_error(station_name, "CALL dc.get_channel_id failed in send_ass");
    }

//memset(&set_arg[0], '\0', 100);
strcpy(set_arg, "SET @Mp4_File_Name = '");
strcat(set_arg, mount_name);
strcat(set_arg, "'");
if (mysql_query(conn, set_arg))      // set argument
    {
    fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
    send_error(station_name, "SET @Mp4_File_Name failed in send_ass");
    }

strcpy(set_arg, "SET @Backup = ");
snprintf(buffer, 12, "%d", global->g_Backup);
strcat(set_arg, buffer);            // g_Backup not escaped!
if (mysql_query(conn, set_arg))      // set argument
    {
    fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
    send_error(station_name, "SET @Backup failed in send_ass");
    }

if (mysql_query(conn, set_arg))      // set argument
    {
    fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
    send_error(station_name, "SET @Backup failed in send_ass");
    }
printf(KRED "g_Backup: %d\n" KNRM, global->g_Backup);
//memset(&set_arg[0], '\0', 100);
strcpy(set_arg, "SET @Create_at = ");   // note: create_at already has single quotes
strcat(set_arg, create_at);
if (mysql_query(conn, set_arg))      // set argument
    {
    fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
    send_error(station_name, "SET @Create_at failed in send_ass");
    }

//memset(&set_arg[0], '\0', 100);
strcpy(set_arg, "SET @Finish_at = ");   // note: finish_at already has single quotes
strcat(set_arg, finish_at);
if (mysql_query(conn, set_arg))      // set argument
    {
    fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
    send_error(station_name, "SET @MFinish_at failed in send_ass");
    }

stream = fopen(ass_file, "r");
if (stream == NULL) exit(EXIT_FAILURE);

while ((read = getline(&line, &len, stream)) != -1)
    {
    index = 9;     // index 8 is end of Dialogue: go past 9 commas to where styles and text start (10th field of csv file part of .ass)
    //printf("Retrieved line of length %zu :\n", read);
    //printf("%s\n", line);
    //memset(&str_start[0], '\0', 12);
    str_start[0] = '\0';
    strncpy(str_start, line, 9);    // first 9 text letters into str_start
    //printf("str_start: %s\n", str_start);
    if(strncmp("Dialogue:", str_start, 9) == 0)      // if line is dialog
        {
        cc_num++;
        strcpy(set_arg, "SET @CC_Num = ");
        snprintf(buffer, 12, "%d", cc_num);
        strcat(set_arg, buffer);            // CC_Num not escaped!
        if (mysql_query(conn, set_arg))      // set argument
            {
            fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
            send_error(station_name, "SET @CC_num failed in send_ass");
            }

        strcpy(set_arg, "SET @Date_Time = '");  //Date_Time is start & finish time of CC display measured from start of MP4
        //memset(&esc_set_arg[0], '\0', 201);
        esc_set_arg[0] = '\0';
        mysql_real_escape_string(conn, esc_set_arg, &line[12], 21);
        strcat(set_arg, esc_set_arg);
        strcat(set_arg, "'");
        if (mysql_query(conn, set_arg))      // set argument
            {
            fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
            send_error(station_name, "SET @Date_Time failed in send_ass");
            }
        //printf("set_arg: %s\n", set_arg);
        //find Line1-4 and set values in DB
        // go past 9 commas to begin search for Line1
        comma_count = 0;
        while(comma_count < 9 && line[index] != '\n' && line[index] != '\r')  // starts at 0 goes to 8 to find 9 commas to start search for text field, stops looking if EOL found
            {
            if(line[index] == ',')
                {
                comma_count++;
                }
            index++;
            //printf("{ or < ?: %s\n", &line[index]);
            }

        // Looking for styles between {}'s, <>'s or \a's and then setting @Line# = line text found
        while(line[index] != '\n' && line[index] != '\r')       // If at EOL don't look for more CC text
            {
            while(line[index] == '{' || line[index] == '<' || line[index] == '\\' || (line[index] == '\302' && line[index + 1] == '\240')) //'\302' '\240' hidden chars seen a blank space
                {
                switch(line[index])
                    {
                    case '{' :      // move down the line until matching } is found
                        while(line[index] != '}' && line[index] != '\n' && line[index] != '\r')
                            {
                            index++;
                            };
            //printf("found closing } : %s\n", &line[index]);
                        index++;      // end } found move 1 char past it
                        break;

                    case '<' :      // move down the line until matching > is found
                        while(line[index] != '>' && line[index] != '\n' && line[index] != '\r')
                            {
                            index++;
                            };
            //printf("found closing > : %s\n", &line[index]);
                        index++;      // end } found move 1 char past it
                        break;

                    case '\\' :      // move down the line past following character (should always be a char after "\" if it is not in {} or <> pair)
            //printf("found escaped char: %s\n", &line[index]);
                        index = index +2;
                        break;

                    case '\302' :      // skip over no-break spaces between commands (line[index] == '\302' && line[index + 1] == '\240')
            //printf("skipping space : %s\n", &line[index]);
                        index = index +2;
                        break;

                    //case '\240' :      // skip over spaces between commands
                        //index++;
            //printf("skipping space : %s\n", &line[index]);

                    }   // end switch
                }   // end while

            // past all {}, <> and \a, must be at a Line# or EOL
            if(line[index] == '\n' || line[index] == '\r')  // This shouldn't happen because formating should be followed by Line# text, but does occasionally
                {
                fprintf(stderr, KRED "cc_num: %d No text found after formating, Line%d text missing\n" KNRM, cc_num, line_num);
                break;      // EOL Dialogue, leave main while loop.
                }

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
            //printf("1st set_arg: %s\n", set_arg);

            // SET @Line# no longer needed because DB table SRT21 doesn't include individual lines any more, but has been left in
            // so that code didn't need to be changed & individual lines will be available if needed in the future.

            // Crash can occur if Line is too large (37 CC + 13 for "SET @line1 = NULL") & cause Buffer overflow, so do NULL instead
            // Line can be too long when 2nd parentheses not found caused by record error or midline formating or missing commas
            // printf("2nd set_arg is %ld\n", strlen(set_arg));

            if (strlen(set_arg) > 50)
                {
                strcpy(error_string, "CC line too long in: ");
                strcat(error_string, ass_file);
                strcat(error_string, " on: ");
                strcat(error_string, global->g_hostname);
                send_error(station_name, error_string);
                fprintf(stderr, KRED "In %s\n" KNRM, ass_file);
                fprintf(stderr, KRED "%s 2nd set_arg: %s\n" KNRM, station_name, set_arg);
                fprintf(stderr, KRED "2nd set_arg = %ld (> 50) so @Line# set to NULL\n" KNRM, strlen(set_arg));
                switch(line_num)
                    {
                    case 1:
                        strcpy(set_arg, "SET @line1 = NULL");
                        break;
                    case 2:
                        strcpy(set_arg, "SET @line2 = NULL");
                        break;
                    case 3:
                        strcpy(set_arg, "SET @line3 = NULL");
                        break;
                    case 4:
                        strcpy(set_arg, "SET @line4 = NULL");
                    }
                }

            // Rest of non-NULL args need line to be escaped
            scroll = 0;
            switch(line_num)    //Save 1st 3 lines to detect scrolling
                {
                case 1:
                    if(strcmp(set_arg, prev_line2) == 0 || strcmp(set_arg, prev_line3) == 0 || strcmp(set_arg, prev_line4) == 0)
                        {
                        scroll = 1;     // the line has already been seen in previous frame
                        }
                    break;
                case 2:
                    if(strcmp(set_arg, prev_line3) == 0 || strcmp(set_arg, prev_line4) == 0)
                        {
                        scroll = 1;     // the line has already been seen in previous frame
                        }
                    strcpy(prev_line2, set_arg);
                    break;
                case 3:
                    if(strcmp(set_arg, prev_line4) == 0)
                        {
                        scroll = 1;     // the line has already been seen in previous frame
                        }
                    strcpy(prev_line3, set_arg);
                    break;
                case 4:
                    strcpy(prev_line4, set_arg);
                }

            if(cc_num % 6 == 1)
                {
                Six_frames[0] = '\0';   // Start new Six_frames string
                }
            if(cc_num % 6 == 4)
                {
                Six_frames1[0] = '\0';   // Start new Six_frames1 string
                }

            //memset(&esc_set_arg[0], '\0', 201);
            esc_set_arg[0] = '\0';
            mysql_real_escape_string(conn, esc_set_arg, set_arg, strlen(set_arg));

//printf("%s esc_set_arg: %s\n", station_name, esc_set_arg);

            switch(line_num)    //set line to escaped line text or to NULL if already seen in previous frame (scrolling)
                {
                case 1:
                    if(scroll)  // This line has been seen before, don't need it
                        {
                        strcpy(set_arg, "SET @Line1 = NULL");
                        }
                    else
                        {
                        strcat(Six_frames, set_arg);
                        strcat(Six_frames, " ");
                        strcat(Six_frames1, set_arg);
                        strcat(Six_frames1, " ");

                        strcpy(set_arg, "SET @Line1 = '");
                        strcat(set_arg, esc_set_arg);
                        strcat(set_arg, "'");
                        }
                    break;
                case 2:
                    if(scroll)  // This line has been seen before, don't need it
                        {
                        strcpy(set_arg, "SET @Line2 = NULL");
                        }
                    else
                        {
                        strcat(Six_frames, set_arg);
                        strcat(Six_frames, " ");
                        strcat(Six_frames1, set_arg);
                        strcat(Six_frames1, " ");

                        strcpy(set_arg, "SET @Line2 = '");
                        strcat(set_arg, esc_set_arg);
                        strcat(set_arg, "'");
                        }
                    break;
                case 3:
                    if(scroll)  // This line has been seen before, don't need it
                        {
                        strcpy(set_arg, "SET @Line3 = NULL");
                        }
                    else
                        {
                        strcat(Six_frames, set_arg);
                        strcat(Six_frames, " ");
                        strcat(Six_frames1, set_arg);
                        strcat(Six_frames1, " ");

                        strcpy(set_arg, "SET @Line3 = '");
                        strcat(set_arg, esc_set_arg);
                        strcat(set_arg, "'");
                        }

                    break;
                case 4:
                    strcat(Six_frames, set_arg);
                    strcat(Six_frames, " ");
                    strcat(Six_frames1, set_arg);
                    strcat(Six_frames1, " ");

                    strcpy(set_arg, "SET @Line4 = '");   // even if scrolling line4 should be new text
                    strcat(set_arg, esc_set_arg);
                    strcat(set_arg, "'");
                }

// printf("CC: %d, Six_frames: %s\n", cc_num, Six_frames);

            // SET @Line# no longer needed because DB table SRT21 doesn't include individual lines any more, but has been left in
            // so that code didn't need to be changed & individual lines will be available if needed in the future.

            //if (mysql_query(conn, set_arg))      // set Line# argument
            //    {
            //    fprintf(stderr, KRED "set_arg was: %s  MySQL Error: %s\n" KNRM, set_arg, mysql_error(conn));
            //    send_error(station_name, "SET @Line? failed in send_ass()");
            //    }
            line_num++;     // back up to while to look for next Line
            }   //end while find Lines and set Line#

        //printf("line_num: %d\n", line_num);

    if(line[index] == '\n' || line[index] == '\r')     // if at EOL make rest of lines NULL
            {
            if(line_num == 2)     // if Line1 has EOL make Line2 = NULL
                {
                strcpy(set_arg, "SET @Line2 = NULL");
                if (mysql_query(conn, set_arg))      // set argument
                    {
                    fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
                    send_error(station_name, "SET @Line2 NULL failed in send_ass");
                    }
                line_num++;
                }

            if(line_num == 3)
                {
                strcpy(set_arg, "SET @Line3 = NULL");
                if (mysql_query(conn, set_arg))      // set argument
                    {
                    fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
                    send_error(station_name, "SET @Line3 NULL failed in send_ass");
                    }
                line_num++;
                }

            if(line_num == 4)
                {
                strcpy(set_arg, "SET @Line4 = NULL");
                if (mysql_query(conn, set_arg))      // set argument
                    {
                    fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
                    send_error(station_name, "SET @Line4 NULL failed in send_ass");
                    }
                line_num++;
                }
            }   // end if make rest of lines NULL

        line_num = 1;   //reset line_num back to 1

        if(cc_num % 6 == 0)     // Every 6th frame starting at CC:6
            {
            esc_set_arg[0] = '\0';
            mysql_real_escape_string(conn, esc_set_arg, Six_frames, strlen(Six_frames));
            strcpy(set_arg, "SET @Cat_Frames = '");
            strcat(set_arg, esc_set_arg);
            strcat(set_arg, "'");
            }
        else if(cc_num % 6 == 3)     // Every 6th frame starting at CC:3
            {
            esc_set_arg[0] = '\0';
            mysql_real_escape_string(conn, esc_set_arg, Six_frames1, strlen(Six_frames1));
            strcpy(set_arg, "SET @Cat_Frames = '");
            strcat(set_arg, esc_set_arg);
            strcat(set_arg, "'");
            }
        else
            {
            strcpy(set_arg, "SET @Cat_Frames = NULL");
            }

        if (mysql_query(conn, set_arg))      // set argument
            {
            fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
            send_error(station_name, "SET @Cat_Frames failed in send_ass");
            }

        if ((cc_num % 6 == 0) || (cc_num % 6 == 3)) // only send lines where Six_Frames isn't NULL
            {
            if (mysql_query(conn, "CALL dc.Insert_srt21(@Channel_Id, @Mp4_File_Name, @CC_Num, @Date_Time, @Create_at, @Finish_at, @Cat_Frames, @Backup)"))
                {
                strncpy(error_str, mysql_error(conn), 198);
                send_error(station_name, error_str);
                fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
                fprintf(stderr, KRED "cc_num: %d %s\n" KNRM, cc_num, line);
                fprintf(stderr, KRED "ass_file: %s\n" KNRM, ass_file);
                    //exit(EXIT_FAILURE);
                }
            }
        //fprintf(stderr, KRED "cc_num: %d %s\n" KNRM, cc_num, line);
        }   // if .ass file line is Dialogue
    }   //  get lines while

free(line);
fclose(stream);
mysql_close(conn);

fprintf(stderr, KGRN "%d CC lines sent to DB\n" KNRM, cc_num);

return 0;

//exit(EXIT_SUCCESS);
}   //end send_ass

int open_dvr(char *adapter, char *station, pid_t *PID_dvr)
    {
//****************Open dvr*****************
    *PID_dvr = fork();
    printf(KNRM "***PID_dvr%s: %d\n", adapter, *PID_dvr);
    if(*PID_dvr < 0)
        {
        perror("Fork dvr failed");
        sleep(5);
        exit(EXIT_FAILURE);
        }
    else if(*PID_dvr == 0)   // ********Begin dvr0 Child process*********
        {
        setpgid(0,0);       // Needed to insure kill will work

        // Send Standard Error output to Null device so it won't mess up terminal output
        // with unnecessary output
        int devNULL = open("/dev/null", O_WRONLY);
        if(dup2(devNULL, STDERR_FILENO) == -1)
            {
            perror("Couldn't dup2 devNULL");
            }
        close(devNULL);

        char *str_station = malloc(strlen(station) + 2);
        assert(str_station);    // check for malloc errors

        strcpy(str_station, station);
        //printf("str_station: %s\n", str_station);

        if(execlp("dvbv5-zap", "dvbv5-zap", "-a", adapter,"-c", global->g_confile, str_station, "-r", (char *)0) < 0)
            {
            printf(KRED "Set dvr%s" KNRM, adapter);
            perror("to record failed" KNRM);
            send_error(station, "dvbv5-zap failed");
            sleep(5);
            }

        free(str_station);
        exit(EXIT_FAILURE); // should return indicating failure if station is lost
        }
    return 0;
    }   // end open_dvr

int record_station(char *adapter, int dvr_start, char *station, pid_t *PID_rec)
// adapter 0-7, was dvr restarted, station,
    {
    // *******record from adapter#/dvr0************
    *PID_rec = fork();
    printf(KNRM "***PID_rec%s: %d\n", adapter, *PID_rec);
    if(*PID_rec < 0)
        {
        fprintf(stderr, "Fork rec failed");
        sleep(5);
        exit(EXIT_FAILURE);
        }
    else if(*PID_rec == 0)   // ********Begin rec# Child process*********
        {
        if(dvr_start)  // TODO: check to see if dvr# is ready instead of waiting
            {
            sleep(3);   // Time for dvr to complete setup before start recording
            }
        setpgid(0,0);   //sets group_pid to PID so whole group can be killed

        char error_str[200];
        time_t rawtime;
        struct tm *formattedtime;
        char str_ffmpeg_cmd[500];   // might want to use malloc because of long station names
        char str_date[30];  //30
        char create_at[24]; //24
        char finish_at[24] = "test";    //24
        char year[12];  //mo, day & year must be larger than expected to work with snprintf
        char mo[12];
        char day[12];
        char str[12];
        char str_base_file_name[100];
        char str_record_dir[100];
        char open_cmd[100];
        char rm_file_path[100];
        int status;
        char err_code[20];
        char str_log_name[20];
        char str_old_log_name[20];
        int begin_min;
        int end_min;
        int err_count[10] = {0,0,0,0,0,0,0,0,0,0};  // TODO: Array probably not needed because only element of adapter used.
        int false_starts = 0;
        int record_fail = 0;    // record_fail starts off false
        struct stat   buffer;
        char    filename_mp4[100];

        int start_min[] = {0,30,7,37,14,44,21,51,28,58};  // an array of min start times where adapter # is the index
        // when `g_mod` is 60 then the above default `start_min` array is used

        if(global->g_mod == 10)     // g_mod = 10 means that that 7 minute recordings are being used (2 minutes of overlap)
            {
            start_min[0] = 0;
            start_min[1] = 5;
            start_min[2] = 1;
            start_min[3] = 6;
            start_min[4] = 2;
            start_min[5] = 7;
            start_min[6] = 3;
            start_min[7] = 8;
            start_min[8] = 4;
            start_min[9] = 9;
            }

        if(global->g_mod == 20) // g_mod = 20 means that that 12 minute recordings are being used (2 minutes of overlap)
            {
            start_min[0] = 0;
            start_min[1] = 10;
            start_min[2] = 1;
            start_min[3] = 11;
            start_min[4] = 2;
            start_min[5] = 12;
            start_min[6] = 3;
            start_min[7] = 13;
            start_min[8] = 4;
            start_min[9] = 14;
            }

        strcpy(str_record_dir, global->g_record_dir);
        printf(KNRM "**adapter%s will record in: %s\n", adapter, str_record_dir);

        char *str_station = malloc(strlen(station) + 2);
        assert(str_station);    // check for malloc errors
        strcpy(str_station, station);

        while(1)
            {
            time(&rawtime);
            formattedtime = localtime(&rawtime);
            if(formattedtime->tm_min % global->g_mod == start_min[atoi(adapter)])
                {
                time(&rawtime);                         // Update time following stagger
                formattedtime = localtime(&rawtime);

                // Build date part of file name and creation time (mysql format)
                snprintf(mo, sizeof(mo), "%02i", formattedtime->tm_mon + 1);    //cast int to ascii
                snprintf(day, sizeof(day), "%02i", formattedtime->tm_mday);
                snprintf(year, sizeof(year), "%i", formattedtime->tm_year + 1900);

                strcpy(str_date, year);
                strcat(str_date, "_");
                strcat(str_date, mo);
                strcat(str_date, "_");
                strcat(str_date, day);
                strcat(str_date, "_");

                strcpy(create_at, "'");
                strcat(create_at, year);
                strcat(create_at, "-");
                strcat(create_at, mo);
                strcat(create_at, "-");
                strcat(create_at, day);
                strcat(create_at, " ");

                str[0] = '\0';

                snprintf(str, sizeof(str), "%02i", formattedtime->tm_hour);
                strcat(str_date, str);
                strcat(str_date, "-");
                strcat(create_at, str);
                strcat(create_at, ":");

                begin_min = formattedtime->tm_min;
                snprintf(str, sizeof(str), "%02i", formattedtime->tm_min);
                strcat(str_date, str);
                strcat(str_date, "-");
                strcat(create_at, str);
                strcat(create_at, ":");

                snprintf(str, sizeof(str), "%02i", formattedtime->tm_sec);
                strcat(str_date, str);
                strcat(create_at, str);
                strcat(create_at, "'\n");

                strcpy(str_base_file_name, str_station);
                strcat(str_base_file_name, "_");
                strcat(str_base_file_name, str_date);
                
                if(global->g_mod == 10)
                    {
                    // -t doesn't work if there isn't any CC so use timeout as backup ** timeout -s SIGINT -k 60 2050
                    // Commandline timeout preceeds ffmpeg command, asks ffmpeg to stop (SIGINT) at 430sec kills (SIGTERM) 60sec later
                    // Analyze until 7sec or 7mb of data which ever comes first, default 5M, -sub_charenc UTF-8 must be before -i
                    strcpy(str_ffmpeg_cmd, "timeout -s SIGINT -k 60 430 ffmpeg -nostdin -loglevel 32 -y -f lavfi -t 420 -probesize ");
                    }
                else if(global->g_mod == 60)
                    {
                     // Commandline timeout preceeds ffmpeg command, asks ffmpeg to stop (SIGINT) at 2050sec kills (SIGTERM) 60sec later
                    strcpy(str_ffmpeg_cmd, "timeout -s SIGINT -k 60 1930 ffmpeg -nostdin -loglevel 32 -y -f lavfi -t 1920 -probesize ");
                    }
                else if(global->g_mod == 20){

                    strcpy(str_ffmpeg_cmd, "timeout -s SIGINT -k 60 730 ffmpeg -nostdin -loglevel 32 -y -f lavfi -t 720 -probesize ");
                    }

                strcat(str_ffmpeg_cmd, global->g_size);
                strcat(str_ffmpeg_cmd, " -analyzeduration ");
                strcat(str_ffmpeg_cmd, global->g_size);
                strcat(str_ffmpeg_cmd, " -i movie='/dev/dvb/adapter");
                strcat(str_ffmpeg_cmd, adapter);    //-b:v 1500K -b:a 128K
                strcat(str_ffmpeg_cmd, "/dvr0':s=dv+da[out0+subcc][out1] -preset ");
                strcat(str_ffmpeg_cmd, global->g_preset);

                if(global->g_mod == 10)
                    {
                    strcat(str_ffmpeg_cmd, " -c:a aac -t 420 '");
                    }
                else if(global->g_mod == 60)
                    {
                    strcat(str_ffmpeg_cmd, " -c:a aac -t 1920 '");
                    }
                else if(global->g_mod == 20){
                    strcat(str_ffmpeg_cmd, " -c:a aac -t 720 '");
                }

                strcat(str_ffmpeg_cmd, str_record_dir);
                strcat(str_ffmpeg_cmd, "/");
                strcat(str_ffmpeg_cmd, str_base_file_name);
                strcat(str_ffmpeg_cmd, ".mp4' ");
                strcat(str_ffmpeg_cmd, "-map s ");

                if(global->g_mod == 10)
                    {
                    strcat(str_ffmpeg_cmd, "-t 420 '");
                    }
                else if(global->g_mod == 60)
                    {
                    strcat(str_ffmpeg_cmd, "-t 1920 '");
                    }
                else if(global->g_mod == 20){
                    strcat(str_ffmpeg_cmd, "-t 720 '");
                }

                strcat(str_ffmpeg_cmd, str_record_dir);
                strcat(str_ffmpeg_cmd, "/");
                strcat(str_ffmpeg_cmd, str_base_file_name);
                strcat(str_ffmpeg_cmd, ".vtt' '");

                strcat(str_ffmpeg_cmd, str_record_dir);
                strcat(str_ffmpeg_cmd, "/");
                strcat(str_ffmpeg_cmd, str_base_file_name);
                strcat(str_ffmpeg_cmd, ".ass' 2> ffmpg_error");
                strcat(str_ffmpeg_cmd, adapter);
                strcat(str_ffmpeg_cmd, ".log");

                // keep a copy of previous log
                strcpy(str_old_log_name, "ffmpg_error");
                strcat(str_old_log_name, adapter);
                strcat(str_old_log_name, "_1.log");
                strcpy(str_log_name, "ffmpg_error");
                strcat(str_log_name, adapter);
                strcat(str_log_name, ".log");
                rename(str_log_name, str_old_log_name);
//printf(KNRM "**Stage8\n");
            //char *str_ffmpeg_cmd = "ffmpeg -loglevel 40 -y -f lavfi -t '60' -i movie='/dev/dvb/adapter0/dvr0':s=dv+da[out0+subcc][out1] -preset ultrafast -strict -2 -c:a aac -b:v 1500K -b:a 128K test.mp4 -t '60' -map s test.ass > ffmpglog";
            // TODO: start a recording, error check to make sure drv0 available
                if(global->g_show_cmd != 0)
                    {
                    printf("%s\n", str_ffmpeg_cmd);
                    }

                printf(KGRN "**adapter%s record start %s: %s" KNRM, adapter, station, asctime(formattedtime));



                status = system(str_ffmpeg_cmd);  // Record TV as .mpg and .ass on dvr0

printf("%s exit status: %d WEXITSTATUS: %d \n", station, status, WEXITSTATUS(status));

                if(status >= 0)
                    {
                    if((WEXITSTATUS(status) == 0) || (WEXITSTATUS(status) == 124))  // 0 error returned by ffmpeg when recording correctly stopped by -t
                        {                                                           // 124 returned when timeout stopped ffmpeg with empty .ass (no CC)
                        // Build finish time (mysql format)
                        time(&rawtime);
                        formattedtime = localtime(&rawtime);
                        snprintf(mo, sizeof(mo), "%02i", formattedtime->tm_mon + 1);    //cast int to ascii
                        snprintf(day, sizeof(day), "%02i", formattedtime->tm_mday);
                        snprintf(year, sizeof(year), "%i", formattedtime->tm_year + 1900);

                        strcpy(finish_at, "'");
                        strcat(finish_at, year);
                        strcat(finish_at, "-");
                        strcat(finish_at, mo);
                        strcat(finish_at, "-");
                        strcat(finish_at, day);
                        strcat(finish_at, " ");

                        str[0] = '\0';

                        snprintf(str, sizeof(str), "%02i", formattedtime->tm_hour);

                        strcat(finish_at, str);
                        strcat(finish_at, ":");

                        end_min = formattedtime->tm_min;
                        snprintf(str, sizeof(str), "%02i", formattedtime->tm_min);
                        strcat(finish_at, str);
                        strcat(finish_at, ":");

                        snprintf(str, sizeof(str), "%02i", formattedtime->tm_sec);
                        strcat(finish_at, str);
                        strcat(finish_at, "'\n");

                        printf(KGRN "**%s finished recording on adapter%s\n" KNRM, str_base_file_name, adapter);
                        if(WEXITSTATUS(status) == 124)
                            {
                            printf(KRED "**Timeout stopped recording\n" KNRM);
                            }
                        strcpy(open_cmd, str_record_dir);
                        strcat(open_cmd, "/");
                        strcat(open_cmd, str_base_file_name);
//printf("begin_min: %d, end_min: %d\n", begin_min, end_min);
                        //make a .0fn file containing create and finish time to to indicate recording finished
                        if(begin_min != end_min)    // If begin_min == end_min then recording lasted less than a min, don't archive
                            {
                            strcpy(filename_mp4, open_cmd);
                            strcat(filename_mp4, ".mp4");
                            if(stat(filename_mp4, &buffer) != 0)
                                {
                                printf("Error: %s not found, station probably not locked", filename_mp4);
                                send_error(station, "No Mp4 file, station probably not locked");
                                record_fail = 1;
                                }
                            else
                                {
                                record_fail = 0;    // a recording of more than a minute happened so it didn't fail
                                //printf("%s\n", str_base_file_name);
                                int fd = open(open_cmd, O_RDWR | O_CREAT, S_IRUSR | S_IRGRP | S_IROTH);
                                if(fd < 0)
                                    {
                                    perror("Open: ");
                                    }
                                else
                                    {
                                    // Write creat_at an finish_at into 0fn file
                                    if(write(fd, create_at, 22) < 0)
                                        {
                                        perror("Write create_at to file: ");
                                        }
                                    if(write(fd, finish_at, 22) < 0)
                                        {
                                        perror("Write finish_at to file: ");
                                        }
                                    }
                                close(fd);
                                // Rename makes sure the .0fn file has been fully written before load processing
                                strcpy(rm_file_path, open_cmd);
                                strcat(rm_file_path, ".0fn");
                                if(rename(open_cmd, rm_file_path) == -1)
                                    {
                                    perror("Rename .0fn");
                                    }
                                }
                            }
                        else    // Delete short false start files.
                            {
                            false_starts += 1;
                            record_fail = 1;    // record_fail is true, reset to 0 if followed by a successful recording
                            sprintf(error_str, "**Remove false start a%s %d: %s.mp4", adapter, false_starts, open_cmd);
                            //send_error(station, error_str);
                            printf(KRED "%s\n" KNRM, error_str);
                            strcpy(rm_file_path, open_cmd);
                            strcat(rm_file_path, ".mp4");
                            if(remove(rm_file_path) == -1)
                                {
                                perror("Remove short .mp4");
                                }
                            strcpy(rm_file_path, open_cmd);
                            strcat(rm_file_path, ".vtt");
                            if(remove(rm_file_path) == -1)
                                {
                                perror("Remove short .vtt");
                                }
                            strcpy(rm_file_path, open_cmd);
                            strcat(rm_file_path, ".ass");
                            if(remove(rm_file_path) == -1)
                                {
                                perror("Remove short .ass");
                                }
                            }
                        }
                    else    // 0 or 124 error for successful record not returned so must be a real error
                        {
                        sprintf(error_str, "ffmpeg adapter%s error = %i", adapter, WEXITSTATUS(status));
                        send_error(station, error_str);
                        printf(KRED "%s\n" KNRM, error_str);
                        strcpy(str_log_name, "ffmpg_error");
                        strcat(str_log_name, adapter);
                        strcat(str_log_name, "_code");
                        sprintf(err_code, "%d", WEXITSTATUS(status));
                        strcat(str_log_name, err_code);
                        strcat(str_log_name, "-");
                        err_count[atoi(adapter)] += 1;
                        sprintf(err_code, "%d", err_count[atoi(adapter)]);
                        strcat(str_log_name, err_code);
                        strcat(str_log_name, ".log");
                        rename(str_old_log_name, str_log_name);
                        // TODO: if error 1 delete failed .ass and .mp4 probably stopped too soon
                        // Otherwise leave it for use or examination
                        }
                    }
                else        // negative status means process couldn't be started
                    {
                    sprintf(error_str, "Error: system couldn't run ffmpeg command adapter%s: error %i\n", adapter, WEXITSTATUS(status));
                    send_error(station, error_str);
                    printf(KRED "%s\n" KNRM, error_str);
                    }
                }
            else if(record_fail == 1)  // if recording couldn't start in 1st minute generare an error
                {
                record_fail = 0;    // reset record_fail
                sprintf(error_str, "a%s-fs%d: %s.mp4 FAILED to record", adapter, false_starts, open_cmd);
                send_error(station, error_str);
                printf(KRED "%s\n" KNRM, error_str);
                }
            // Won't get here for 7 or 30 min if a recording has started, else while() cycles every 5 sec with
            // following sleep(5)
            sleep(5);       // looking for start time every 5 seconds
            }   // end while(1)

        exit(EXIT_SUCCESS);
        }   // end record from dvr
    return 0;
    }   //end record_station

int load_Arc_DB(char *argv1,char *argv2, char *argv3, char *argv4, char *archive_dir1, char *archive_dir2, char *archive_dir3, char *archive_dir4, char *mount1, char *mount2, char *mount3, char *mount4)
    {
    PID_load = fork();
    printf(KNRM "***PID_load: %d\n", PID_load);
    if(PID_load < 0)
        {
        fprintf(stderr, KRED "Fork load failed" KNRM);
        sleep(5);
        exit(EXIT_FAILURE);
        }
    else if(PID_load == 0)   // ********Begin load Child process*********
        {
        setpgid(0,0);   //sets group_pid to PID so whole group can be killed

        struct dirent **namelist;
        int i,n, status;
        int length;
        char basename[50] = "";
        char extension[6] = "";
        char fullname[55] = "";
        char oldbasename[50] = "";
        char file_path[200] = "";
        char fin_file_path[200];
        char move_cmd[300] = "";
        char station[20] = "";
        char archive_file[150] = "";
        char mount_file[150] = "";
        FILE *stream;
        size_t len = 0;
        ssize_t read;
        char create_at[24];
        char finish_at[24];
        int archived_ok = 1;    // equals true unless move of mp4 or ass fails, must be true to remove .0fn file
        MYSQL *conn;
        char set_arg[200];

        printf(KNRM "*Load waiting for finished recordings in: %s\n", global->g_record_dir);

        while(1)
            {
            //memset(&oldbasename[0], '\0', 50);
            oldbasename[0] = '\0';
//printf("++++Load1++++");
            n = scandir(global->g_record_dir, &namelist, 0, alphasort);
            if (n < 0)
                {
                perror("scandir");
                }
            else   /* Go through entire directory directory
                    files list by newest first then: .0fn, .ass, .mp4

                    will need to sleep(5) then loop after test */
                {
                for (i = 2; i < n; i++)     // skip . and .. start with i=2
                    {
                    //for(length = 0; namelist[i]->d_name[length] != '\0'; ++length);
                    //length -= 4;
                    length = strlen(namelist[i]->d_name) - 4;   // position of extension in d_name
                    if(length > 14)     // if name large enough be a video file
                        {
                        //memset(&fullname[0], '\0', 55);
                        strcpy(fullname, namelist[i]->d_name);

                        //memset(&basename[0], '\0', 50);
                        strcpy(basename, namelist[i]->d_name);
                        //memset(&basename[length], '\0', 50 - length);   // terminates string at length position
                        basename[length] = '\0';    // terminates string at length position

                        //memset(&extension[0], '\0', 5);
                        strcpy(extension, &namelist[i]->d_name[length]);    // extract 4 char extension

                        //printf("***********basename/extension/length: %s  %s  %i\n", basename, extension, length);

                        if((strcmp(extension, ".0fn") == 0) && (oldbasename[0] == '\0'))    // empty oldbasename is flag for start a new .0fn->.ass->.mp4->.vtt search
                            {
                            strcpy(oldbasename, basename);      // oldbasename used to find ass, mp4 and .vtt with same basename
                            //memset(&fin_file_path[0], '\0', 200);
                            strcpy(fin_file_path, global->g_record_dir);
                            strcat(fin_file_path, "/");
                            strcat(fin_file_path, fullname);

                            stream = fopen(fin_file_path, "r");
                            char *line = NULL; // Declaration must be in same scope as free()
                            if (stream == NULL)
                                {
                                printf(KRED "Error: FIN FILE Stream is NULL\n" KNRM);
                                sleep(5);
                                exit(EXIT_FAILURE);
                                }

                            // Read create and finish times from .0fn file for send_ass() parameters
                            //memset(&create_at[0], '\0', 24);
                            if((read = getline(&line, &len, stream)) != -1)
                                {
                                line[strcspn(line, "\n")] = '\0';       // 1st get rid of any newline at end of line string
                                line[strcspn(line, "\r")] = '\0';       // then get rid of any carriage rtn at end of line string
                                strcpy(create_at, line);
                                }
                            else
                                {
                                perror("Get create_at");
                                }
                            //printf ("line: %s len: %zu\n", line, strlen(line));
                            //memset(&finish_at[0], '\0', 24);
                            if((read = getline(&line, &len, stream)) != -1)
                                {
                                line[strcspn(line, "\n")] = '\0';       // 1st get rid of any newline at end of line string
                                line[strcspn(line, "\r")] = '\0';       // then get rid of any carriage rtn at end of line string
                                strcpy(finish_at, line);
                                }
                            else
                                {
                                perror("Get finish_at");
                                }
                            //printf ("line: %s len: %zu\n", line, strlen(line));

                            free(line);
                            fclose(stream);
                            //printf("***%s\n", namelist[i]->d_name);
                            //printf("***%s\n", file_path);
                            }   // End if .0fn

                        // if the right basename .ass, .mp4 or .vtt found send it to archive
                        // the new basename == oldbasename only if the  oldbasename is the same one set by the .ofn
                        if(((strcmp(extension, ".vtt") == 0) || (strcmp(extension, ".ass") == 0) || (strcmp(extension, ".mp4") == 0)) && (strcmp(oldbasename, basename) == 0))
                            {
                        //printf("***********basename/extension/length: %s  %s  %i\n", basename, extension, length);
                            //memset(&file_path[0], '\0', 200);
                            strcpy(file_path, global->g_record_dir);
                            strcat(file_path, "/");
                            strcat(file_path, fullname);
                            //printf("***Move archive_dir1: %s\n", archive_dir1);
                            //printf("***Move file: %s\n", namelist[i]->d_name);
                            //printf("***Move file path: %s\n", file_path);
                            //memset(&move_cmd[0], '\0', 300);
                            strcpy(move_cmd, "mv -f '");
                            strcat(move_cmd, file_path);
                            strcat(move_cmd, "' '");

                            //printf("0move_cmd: %s\n", move_cmd);
                            //printf("0move_cmd: %s\n", argv[1]);
                            //printf("0move_cmd: %s\n", fullname);
                            //printf("0move_cmd: %zu\n", strlen(argv[1]));
                            //memset(&station[0], '\0', 20);
                            station[0] = '\0';
                            //memset(&archive_file[0], '\0', 150);
                            archive_file[0] = '\0';
                            //memset(&mount_file[0], '\0', 150);
                            mount_file[0] = '\0';

                            // Move to the correct archive or mount directory

//printf("argc:%d, argv1:%s argv2:%s fullname:%s length:%zu\n", argc, argv1, argv2, fullname, strlen(argv1));

                            if(strncmp(argv1, fullname, strlen(argv1)) == 0)    // if 1 station argv[1] must exist to get here
                                {
                                strcat(move_cmd, archive_dir1);
                                strcpy(station, argv1);
                                strcpy(archive_file, archive_dir1);
                                strcpy(mount_file, mount1);
                                //printf("1move_cmd: %s\n", move_cmd);
                                }
                            else if((global->g_station_count > 1) && (strncmp(argv2, fullname, strlen(argv2)) == 0))   // if 2nd station
                                {
                                strcat(move_cmd, archive_dir2);
                                strcpy(station, argv2);
                                strcpy(archive_file, archive_dir2);
                                strcpy(mount_file, mount2);
                                //printf("2move_cmd: %s\n", move_cmd);
                                }
                            else if((global->g_station_count > 2) && (strncmp(argv3, fullname, strlen(argv3)) == 0))   // if 3rd station
                                {
                                strcat(move_cmd, archive_dir3);
                                strcpy(station, argv3);
                                strcpy(archive_file, archive_dir3);
                                strcpy(mount_file, mount3);
                                //printf("3move_cmd: %s\n", move_cmd);
                                }
                            else if((global->g_station_count > 3) && (strncmp(argv4, fullname, strlen(argv4)) == 0))   // if 4th station
                                {
                                strcat(move_cmd, archive_dir4);
                                strcpy(station, argv4);
                                strcpy(archive_file, archive_dir4);
                                strcpy(mount_file, mount4);
                                //printf("4move_cmd: %s\n", move_cmd);
                                }
                            else
                                {
                                printf(KRED "Error: couldn't determine archive directory\n" KNRM);
                                }

                            if(n > 500)
                                {
                                send_error(station, "Warning Videos directory has over 500 files");
                                }

                            strcat(move_cmd, "'");

                            strcat(archive_file, "/");
                            strcat(archive_file, oldbasename);
                            strcat(archive_file, ".mp4");

                            strcat(mount_file, "/");
                            strcat(mount_file, oldbasename);
                            strcat(mount_file, ".mp4");

                            if(strcmp(extension, ".ass") == 0)
                                {
                                // Send ass data to DB using this program's send_ass() function
//printf("******arc_f: %s mnt_f: %s\n", archive_file, mount_file);
//printf("******fp: %s station: %s g_mount: %s\n", file_path, station, g_mount);

// TODO if call to send_ass() causes crash you shouldn't call it again, move file to failed dir instead

                                if(strcmp(global->g_mount, "none") == 0)    // mp4's and frontend on recording machine
                                    {
                                    if(send_ass(file_path, station, archive_file, create_at, finish_at))    //  If ass fails to send leave .ass in record_dir
                                        {
                                        perror("send_ass_arc fail");
                                        archived_ok = 0;
                                        }
                                    }
                                else            // mp4's accessed by frontend server using NFS mount point
                                    {
                                    if(send_ass(file_path, station, mount_file, create_at, finish_at))  //  If ass fails to send leave .ass in record_dir
                                        {
                                        perror("send_ass_mnt fail");
                                        archived_ok = 0;
                                        }
                                        // TODO: Don't delete files with .0fn in archive_maint()
                                    }
                                }   // End if .ass

                            else if(strcmp(extension, ".vtt") == 0)
                                {
                                //memset(&oldbasename[0], '\0', 50); // .vtt the last file where oldbasename == basename has been found, start a new search for finished videos
                                oldbasename[0] = '\0';
                                archived_ok = 1;    // reset for next try at archiving
                                }
//printf("move_cmd: %s\n", move_cmd);
                            status = system(move_cmd);  // move .ass, .mp4 or .vtt to Video archive
                            //printf("4move_cmd: %s\n", move_cmd);

                            if(status >= 1)
                                {
                                printf(KRED "Archive error = %i, %s\n" KNRM, WEXITSTATUS(status), file_path);
                                archived_ok = 0;
                                sleep(5);
                                //exit(EXIT_FAILURE);
                                }
                            else
                                {
                                printf (KNRM "*%s file Archived\n", file_path);
                                if(strcmp(extension, ".mp4") == 0)
                                    {
                                        char asr_cmd[600]; // Buffer for long paths
                                        char *file_to_transcribe;
                                        if(strcmp(global->g_mount, "none") == 0)
                                        {
                                            file_to_transcribe = archive_file;
                                        }
                                        else
                                        {
                                            file_to_transcribe = mount_file;
                                        }
                                        // TODO: SET UP PLACE FOR PYTHON SCRIPTS TO BE USED - WORK WITH ARYAN
                                        sprintf(asr_cmd, "/usr/bin/python3 /home/henry/scripts/transcribe.py '%s'", file_to_transcribe);
                                        strcat(asr_cmd, " &");
                                        printf(KGRN "Triggering ASR job for: %s\n" KNRM, file_to_transcribe);
                                        system(asr_cmd);
                                    }
                                }

                            if(archived_ok && (strcmp(extension, ".vtt") == 0))  // .0fn->.ass->.mp4->.vtt if .mp4, .ass and .vtt were sucessfully processed remove .0fn
                                {
                                if(remove(fin_file_path))
                                    {
                                    perror("remove .0fn file");
                                    }
                                else
                                    {
                                    printf(KNRM "*%s.0fn removed\n", oldbasename);
                                    //printf(KNRM "%s %s %s\n", finish_at, g_hostname, station);
                                    // Connect to database, if connection fails exit with fail
                                    conn = mysql_init(NULL);
                                    if (!mysql_real_connect(conn, g_server, g_user, g_password, g_database, 0, NULL, 0))
                                        {
                                        fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
                                        }
                                    else
                                        {
                                        if (mysql_query(conn, "SET NAMES 'utf8'")) // set argument so MySQL knows client sending utf8 chars
                                            {
                                            fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
                                            }
                                        else
                                            {
                                            strcpy(set_arg, "SET @Check_Finish_At = ");   // note: finish_at already has single quotes
                                            strcat(set_arg, finish_at);
                                            //strcat(set_arg, "'");
                                            if (mysql_query(conn, set_arg))      // set argument
                                                {
                                                fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
                                                }
                                            strcpy(set_arg, "SET @Check_Host_Name = '");   // note: finish_at already has single quotes
                                            strcat(set_arg, global->g_hostname);
                                            strcat(set_arg, "'");
                                            if (mysql_query(conn, set_arg))      // set argument
                                                {
                                                fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
                                                }
                                            strcpy(set_arg, "SET @Check_Station = '");   // note: finish_at already has single quotes
                                            strcat(set_arg, station);
                                            strcat(set_arg, "'");
                                            if (mysql_query(conn, set_arg))      // set argument
                                                {
                                                fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
                                                }
                                            strcpy(set_arg, "CALL dc.Insert_Checkin(@Check_Finish_At, @Check_Host_Name, @Check_Station)");   // note: finish_at already has single quotes
                                            if (mysql_query(conn, set_arg))      // set argument
                                                {
                                                fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
                                                }
                                            }
                                        }
                                    mysql_close(conn);
                                    }
                                }
                            //printf("********%s\n", archive_file);
                            //printf("********** extension: %s\n", extension);
                            }   //End if .ass or .mp4
                        }   // End if length > 14
//printf("before free %d\n", i);
                    free(namelist[i]);
//printf("after free\n");
                    }   // End for namelist[i]
                }
            free(namelist);
            sleep(5);

            }   // end while(1)

        exit(EXIT_SUCCESS);
        }
    return 1;
    }

void assert_rec_process(pid_t pid, char *process, int *loop_count, int *start)
    {
    int wait_status;
    if(waitpid(pid, &wait_status, WNOHANG) != pid) // waitpid returns 0 if PID_dvr0 hasn't terminated
        {
        if(!(*loop_count % 10))
            {
            printf(KNRM "%s-", process); // waitpid returns 0 if the process is still running which is OK
            }
        *start = 0;
        }
    else
        {
        printf(KRED "%s failed: " KNRM, process);
        pr_exit(wait_status);
        clean_up(pid, process);   // Cleanup rec process
        *start = 1;     // rec process needs to restart
        }
    }

void assert_dvr_process(pid_t dvr_pid, pid_t rec_pid, char *dvr_process, char *rec_process, int *loop_count, int *dvr_start, int *rec_start)
    {
    int wait_status;
    if(waitpid(dvr_pid, &wait_status, WNOHANG) != dvr_pid) // waitpid returns 0 if PID_dvr0 hasn't terminated
        {
        if(!(*loop_count % 10))
            {
            printf(KNRM "%s-", dvr_process); // waitpid returns 0 if the process is still running which is OK
            }
        *dvr_start = 0;
        }
    else        // rec process can't be running correctly if dvr0 isn't, restart both
        {
        printf(KRED "%s failed: " KNRM, dvr_process);
        pr_exit(wait_status);
        clean_up(rec_pid, rec_process);   // Cleanup rec process
        clean_up(dvr_pid, dvr_process);   // Cleanup dvr process
        *dvr_start = 1;     // dvr process needs to restart
        *rec_start = 1;     // rec process needs to restart
        }
    }

 // Filter allows only mp4, vtt and ass files older than 3 months
 int old_mp4_ass_filter(const struct dirent *ep)
    {
    const char *s = ep->d_name;
    int len = strlen(s) - 4; //index where .mp4, .vtt or .ass starts at end of file name string
    if(len >= 0)
        {
        //Check for date older than g_delete_date
        if((strncmp(&s[len], ".mp4", 4) == 0) || (strncmp(&s[len], ".ass", 4) == 0) || (strncmp(&s[len], ".vtt", 4) == 0))
            {
            //printf("%s < %s\n", s, g_delete_date);
            if(strcmp(s, global->g_delete_date) <= 0)
            return 1;
            }
        }
    return 0;
    }

int archive_maint(pid_t *PID_arc)
    {


    *PID_arc = fork();
    printf(KNRM "***PID_arc: %d\n", *PID_arc);
    if(*PID_arc < 0)
        {
        fprintf(stderr, KRED "Fork arc failed" KNRM);
        sleep(5);
        exit(EXIT_FAILURE);
        }
    else if(*PID_arc == 0)   // ********Begin archive maintenence Child process*********
        {
        setpgid(0,0);   //sets group_pid to PID so whole group can be killed

        struct statvfs vfsbuf;
        int n = 0;
        struct dirent *ep;
        DIR *dp;
        struct dirent **namelist;
        char station_dir[200];
        time_t rawtime;
        struct tm *formattedtime;
        char str[12];
        int count = 0;
        int warnCount = 0;
        char del_file[200];
        int archive_days = 90;
        int files_deleted = 0;  // Set to 1 if any files older than
        char err_str[100];

        while(1)
            {
            if(archive_days >= 50)
                {
                printf(KNRM "Archive Disk set to hold %d days of videos\n", archive_days);
                }
            else
                {
                fprintf(stderr, KRED "WARNING: Archive Disk set to hold %d days of videos\n" KNRM, archive_days);
                warnCount += 1;
                if(warnCount >= 144)  // Just do this warning about once a day
                    {
                    warnCount = 0;
                    sprintf(err_str, "Warning: Archive Disk set to hold %d days of videos", archive_days);
                    send_error("All", err_str);
                    }
                }

            if(statvfs(global->g_arch_dir, &vfsbuf) < 0)  // get g_arch_dir stats
                {
                perror("Archive directory statvfs error");
                exit(EXIT_FAILURE);
                }

            // Caution: Int Division truncates fractional part
            if(((100 * vfsbuf.f_bavail) / vfsbuf.f_blocks) < 10)  // < 10 PERCENT OF ARCHIVE DISK AVAILABLE
                {
                printf(KNRM "Percent of Archive Available: %ld\n", (100 * vfsbuf.f_bavail) / vfsbuf.f_blocks);

                printf(KNRM "Begin deleting old archive files\n");

                files_deleted = 0;  // reset to no files found in this loop iteration

                dp = opendir(global->g_arch_dir);
                if(dp != NULL)
                    {
                    while((ep = readdir(dp)) != NULL) // Loop thru all files & directories in g_arch_dir
                        {
                        // Skip . or .. or .Trash-1000 or lost+found directories
                        if(ep->d_name[0] == '.' || strcmp("lost+found", ep->d_name) == 0)
                            {
                            continue;
                            }

                        // use scandir to to delete old mp4 and ass files
                        // set g_delete_date to 70, 80 or 90 days ago to be used by old_mp4_ass_filter
                        //memset(&g_delete_date[0], '\0', 200);
                        strcpy(global->g_delete_date, ep->d_name);
                        strcat(global->g_delete_date, "_");

                        time(&rawtime);
                        // 7776000 = 60*60*24*90 is 90 day expressed in seconds, 86400 = 60*60*24 = seconds in a day
                        rawtime -= archive_days * 86400;
                        formattedtime = localtime(&rawtime);
                        // Build date part of file name
                        str[0] = '\0';
                        snprintf(str, sizeof(str), "%i", formattedtime->tm_year + 1900);
                        strcat(global->g_delete_date, str);
                        strcat(global->g_delete_date, "_");
                        snprintf(str, sizeof(str), "%02i", formattedtime->tm_mon + 1);    //cast int to ascii
                        strcat(global->g_delete_date, str);
                        strcat(global->g_delete_date, "_");
                        snprintf(str, sizeof(str), "%02i", formattedtime->tm_mday);
                        strcat(global->g_delete_date, str);
                        strcat(global->g_delete_date, "_00-00-00");

                        //memset(&station_dir[0], '\0', 200);
                        strcpy(station_dir, global->g_arch_dir);
                        strcat(station_dir, "/");
                        strcat(station_dir, ep->d_name);

                        printf(KNRM "Scanning %s for old mp4, vtt and ass files.\n", station_dir);

                        n = scandir(station_dir, &namelist, old_mp4_ass_filter, alphasort); // Find all files to be deleted, store in namelist, count in n

                        printf(KNRM "Found %d files older than: %s\n", n, global->g_delete_date);

                        if (n < 0)
                            {
                            perror("Archive scandir");
                            }
                        else    // n == 0 means no files found to delete
                            {
                            if (n > 0)  // Found some files to delete
                                {

                                files_deleted = 1;
                               /* Go through station entire directory directory
                                files listed by newest first then: .mp4, .ass */
                                count = 0;
                                while(n--)
                                    {
                                    // delete as many as 576 mp4 and ass older than g_delete_date (3 months or so)
                                    count++;
                                    if(count <= 576)     // 2 files for 4 stations every 5 min = 2 * 4 * 12 * 6 = 576 (6 hours)
                                        {
                                        //printf("%s\n", namelist[n]->d_name);
                                        //memset(&del_file[0], '\0', 200);
                                        strcpy(del_file, station_dir);
                                        strcat(del_file, "/");
                                        strcat(del_file, namelist[n]->d_name);
                                        if(remove(del_file))
                                            {
                                            perror("remove old archive file");
                                            }

                                        }
                                    free(namelist[n]);
                                    }
                                free(namelist);

                                // since files were found to delete, do the same date scan on the database to remove related entries

                                MYSQL *conn;
                                char set_arg[200];
                                char archive_days_str[10];

                                conn = mysql_init(NULL);
                                if (!mysql_real_connect(conn, g_server, g_user, g_password, g_database, 0, NULL, 0))
                                    {
                                    fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
                                    sleep(5);
                                    exit(EXIT_FAILURE);
                                    }

                                sprintf(archive_days_str, "%d", archive_days); // archive_days begins at 90 days ago, and slowly decrements as more space is needed

                                strcpy(set_arg, "SET @older_than_days = ");
                                strcat(set_arg, archive_days_str); // Delete all entries older than int archive_days days (matches archive video deletion procedure)

                                if (mysql_query(conn, set_arg))      // set argument
                                    {
                                    fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
                                    //exit(EXIT_FAILURE);
                                    }

                                 if (mysql_query(conn, "CALL dc.admin_del_srt21(@older_than_days)")) //deletes all entries older than a certain date
                                    {
                                    fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
                                    }


                                 mysql_close(conn);

                                }
                            }
                        }
                    (void) closedir(dp);
                    if(files_deleted == 0)  // No files found to delete after searching all directories
                        {
                        archive_days -= 5; // reduce number of days files are archived for by 5 to avoid running out of space on archive drive
                        printf(KNRM "archive days reset to: %d\n", archive_days);
                        }
                    }
                else
                    {
                    perror("Couldn't open Archive directory");
                    }
                }


            if(((100 * vfsbuf.f_bavail) / vfsbuf.f_blocks) >= 10)   // If more than 10% of archive drive available check again in 10 min (else check again now)
                {
                sleep(600);    // Wait 10 min to do next check for archive getting too full (600) secs
                }
            }   // end while(1)
        }
    return 0;
    }

    // now unused function that can read configurations from a local config file specified by g_confile
int init_config_local()
    {
    // Setup global vars from DigiClips.conf
    struct stat st;
    FILE *conf_stream;
    ssize_t conf_read;
    char *conf_line = NULL;
    size_t conf_len = 0;


    if(!stat("DigiClips.conf", &st))
        {
        printf(KNRM "DigiClips.conf found. Overriding defaults.\n");
        conf_stream = fopen("DigiClips.conf", "r");
        if (conf_stream == NULL)
            {
            perror("fopen(DigiClips.conf)");
            exit(EXIT_FAILURE);
            }
        while ((conf_read = getline(&conf_line, &conf_len, conf_stream)) != -1) //-1 eof
            {
            conf_line[strcspn(conf_line, "\n")] = '\0';       // 1st get rid of any newline at end of line string
            conf_line[strcspn(conf_line, "\r")] = '\0';       // then get rid of any carriage rtn at end of line string
            printf("Digiclip File");
            printf("%s\n", conf_line);
            if(strncmp(conf_line, "market", 6) == 0)
                {
                strcpy(global->g_market, &conf_line[9]);    // TODO: check for too large market value
                printf(KNRM "market reset to: %s\n", global->g_market);
                }
            if(strncmp(conf_line, "mod", 3) == 0)
                {
                global->g_mod = atoi(&conf_line[6]);
                printf(KNRM "mod reset to: %d\n", global->g_mod);
                }
            if(strncmp(conf_line, "confile", 7) == 0)
                {
                //memset(&g_confile[0], '\0', 100);
                strcpy(global->g_confile, &conf_line[10]);
                printf(KNRM "confile reset to: %s\n", global->g_confile);
                }
            if(strncmp(conf_line, "record_dir", 10) == 0)
                {
                strcpy(global->g_record_dir, &conf_line[13]);
                printf(KNRM "record_dir reset to: %s\n", global->g_record_dir);
                }
            if(strncmp(conf_line, "arch_dir", 8) == 0)
                {
                strcpy(global->g_arch_dir, &conf_line[11]);
                printf(KNRM "arch_dir reset to: %s\n", global->g_arch_dir);
                }
            if(strncmp(conf_line, "server", 6) == 0)
                {
                strcpy(g_server, &conf_line[9]);
                printf(KNRM "server reset to: %s\n", g_server);
                }
            if(strncmp(conf_line, "user", 4) == 0)
                {
                strcpy(g_user, &conf_line[7]);
                printf(KNRM "user reset to: %s\n", g_user);
                }
            if(strncmp(conf_line, "password", 8) == 0)
                {
                strcpy(g_password, &conf_line[11]);
                printf(KNRM "password reset to: %s\n", g_password);
                }
            if(strncmp(conf_line, "mount", 5) == 0)
                {
                strcpy(global->g_mount, &conf_line[8]);
                printf(KNRM "mount reset to: %s\n", global->g_mount);
                }
            if(strncmp(conf_line, "preset", 6) == 0)
                {
                strcpy(global->g_preset, &conf_line[9]);
                printf(KNRM "preset reset to: %s\n", global->g_preset);
                }
            if(strncmp(conf_line, "size", 4) == 0)
                {
                strcpy(global->g_size, &conf_line[7]);
                printf(KNRM "size reset to: %s\n", global->g_size);
                }
            if(strncmp(conf_line, "show_cmd", 8) == 0)
                {
                global->g_show_cmd = atoi(&conf_line[11]);
                printf(KNRM "show_cmd reset to: %d\n", global->g_show_cmd);
                }

            if(strncmp(conf_line, "Backup", 6) == 0)
                {
                global->g_Backup = atoi(&conf_line[9]);
                printf(KNRM "Backup reset to: %d\n", global->g_Backup);
                }
            } //end while
        free(conf_line);
        fclose(conf_stream);
        }
    else
        {
        perror("DigiClips.conf file stat");
        exit(EXIT_FAILURE);
        }
    //exit(EXIT_SUCCESS);

    /* Make sure necessary files, directories exist before continuing */

    if(!stat(global->g_confile, &st))
        {
        printf(KNRM "Using channel config: %s\n", global->g_confile);  // the file exixts
        }
    else if(ENOENT == errno)
        {
        printf(KRED "Can't procede, missing file: %s\n" KNRM, global->g_confile);
        exit(EXIT_FAILURE);
        }
    else
        {
        perror("file stat");
        exit(EXIT_FAILURE);
        }
    return 0;
    }

    // temporary helper method to be moved into init_TVconfig
    // loads most recent remote TVconfig for this hostname upon program start as a starting point
int init_config_remote()
    {
    MYSQL *conn;
    MYSQL_RES *result;
    MYSQL_ROW row;
    int num_fields;
    int num_rows;
    int index = 0;

    // Connect to database, if connection fails exit with fail so load process will restart
    conn = mysql_init(NULL);
    if (!mysql_real_connect(conn, g_server, g_user, g_password, g_database, 0, NULL, 0))
        {
        fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
        sleep(5);
        exit(EXIT_FAILURE);
        }

    if (mysql_query(conn, "CALL dc.Get_TV_config()")) // call data from TV Config for global variables
        {
        fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
        send_error("no_station", "dc.Get_TV_config failed in init_config_remote");
        }

    result = mysql_store_result(conn); // Retrieve Select Query Data
    num_fields = mysql_num_fields(result);
    num_rows = mysql_num_rows(result);
    if (num_fields != 17)
        {
        printf(KRED "Incorrect number of fields in Remote TVConfig: Expected 17, got %d.\n" KNRM, num_fields);
        mysql_close(conn);
        return -1; //fail
        }
    if (num_rows > 0)
        {
        row = mysql_fetch_row(result);
        while (0 != strcmp(row[0], global->g_hostname) && num_rows > index) // Find device's row
            {
            index += 1;
            row = mysql_fetch_row(result);
            }

        if (0 == strcmp(row[0], global->g_hostname)) // If while loop exited with a match
            {
            printf("Loading Previous Remote Configuration:\n"); //Copy all config values into global vars

            // ignore g_version as it is constant

            global->g_mod = atoi(row[3]);
            printf(KNRM "mod set to: %d\n", global->g_mod);

            strcpy(global->g_market, row[4]);
            printf(KNRM "market set to: %s\n", global->g_market);

            strcpy(global->g_confile, row[5]);
            printf(KNRM "confile set to: %s\n", global->g_confile);

            strcpy(global->g_record_dir, row[6]);
            printf(KNRM "record_dir set to: %s\n", global->g_record_dir);

            strcpy(global->g_arch_dir, row[7]);
            printf(KNRM "arch_dir set to: %s\n", global->g_arch_dir);

            strcpy(global->g_mount, row[8]);
            printf(KNRM "mount set to: %s\n", global->g_mount);

            strcpy(global->g_preset, row[9]);
            printf(KNRM "preset set to: %s\n", global->g_preset);

            strcpy(global->g_size, row[10]);
            printf(KNRM "size set to: %s\n", global->g_size);

            global->g_show_cmd = atoi(row[11]);
            printf(KNRM "show_cmd set to: %d\n", global->g_show_cmd);

            global->g_Backup = atoi(row[12]);
            printf(KNRM "Backup set to: %d\n", global->g_Backup);
            // Sanitizes inputs and uses backups as requested by Henry 
            // Station 1
            if (row[13] != NULL && strlen(row[13]) > 0) {
                strcpy(global->Station1, row[13]);
                printf(KNRM "Station 1 set to: %s\n", global->Station1);
                }
                else {
                    strcpy(global->Station1, BACKUP_STATION_1);
                    printf(KRED "Station 1 missing/empty. Using Backup: %s\n" KNRM, global->Station1);
                }
            // Station 2
            if (row[14] != NULL && strlen(row[14]) > 0) {
                strcpy(global->Station2, row[14]);
                printf(KNRM "Station 2 set to: %s\n", global->Station2);
                }
                else {
                    strcpy(global->Station2, BACKUP_STATION_2);
                    printf(KRED "Station 2 missing/empty. Using Backup: %s\n" KNRM, global->Station2);
                }
            // Station 3
            if (row[15] != NULL && strlen(row[15]) > 0) {
                strcpy(global->Station3, row[15]);
                printf(KNRM "Station 3 set to: %s\n", global->Station3);
                }
                else {
                    strcpy(global->Station3, BACKUP_STATION_3);
                    printf(KRED "Station 3 missing/empty. Using Backup: %s\n" KNRM, global->Station3);
                }
            // Station 4
            if (row[16] != NULL && strlen(row[16]) > 0) {
                strcpy(global->Station4, row[16]);
                printf(KNRM "Station 4 set to: %s\n", global->Station4);
                }
                else {
                    strcpy(global->Station4, BACKUP_STATION_4);
                    printf(KRED "Station 4 missing/empty. Using Backup: %s\n" KNRM, global->Station4);
                }

            mysql_free_result(result); // don't forget to do this
            mysql_close(conn);
            return 0; //success
            }

        // if here, while loop exited by index > num_rows, thus without finding a matching hostname
        printf(KRED "No matching device names found in TVConfig, cannot load previous configuration.\n" KNRM);
        mysql_free_result(result); // don't forget to do this
        mysql_close(conn);
        return -1; //fail
        }

    // if here, num_rows is 0 or less
    printf(KRED "No entries found in TVConfig, cannot load previous configuration.\n" KNRM);
    mysql_free_result(result); // don't forget to do this
    mysql_close(conn);
    return -1; //fail
    }

// this function terminates certain processes and alerts main that a restart is necessary.
void restart_main_terminator(int status)
    {
    printf(KNRM "Resetting with code: %d\n", status);
    // -1 means restart everything. 1, 10, 100, 1000, or any summation of the 4 mean restart certain stations

    //if (status == -1 || status % 2 != 0) //status is odd, means Station1 must be reset. See check_config_changes()
    //if(status == -1 || status / 10 % 2 != 0) // Station2 must be reset. See check_config_changes()
    //if(status == -1 || status / 100 % 2 != 0) // Station3 must be reset. See check_config_changes()
    //if(status == -1 || status / 1000 % 2 != 0) // Station4 must be reset. See check_config_changes()

    // The above IF statements are for determining which stations have new values. In the future, the program could gracefully reset one station
    // without resetting all of main. This requires rewriting lots of logic in mainProcess, load, and archive.
    // TODO: gracefully reset only certain stations


    if (status != -1){
        if (status % 2 != 0){//Reset Station1
            clean_up(PID_rec0, "rec0");
            clean_up(PID_dvr0, "dvr0");
            clean_up(PID_rec1, "rec1");
            clean_up(PID_dvr1, "dvr1");
        }

        if (status / 10 % 2 != 0){//Reset Station2
            clean_up(PID_rec2, "rec2");
            clean_up(PID_dvr2, "dvr2");
            clean_up(PID_rec3, "rec3");
            clean_up(PID_dvr3, "dvr3");
        }

        if (status / 100 % 2 != 0){//Reset Station3
            clean_up(PID_rec4, "rec4");
            clean_up(PID_dvr4, "dvr4");
            clean_up(PID_rec5, "rec5");
            clean_up(PID_dvr5, "dvr5");
        }

        if (status / 1000 % 2 != 0){//Reset Station4
            clean_up(PID_rec6, "rec6");
            clean_up(PID_dvr6, "dvr6");
            clean_up(PID_rec7, "rec7");
            clean_up(PID_dvr7, "dvr7");
        }


    }


    if (status == 0)
        {
        return;
        }

    if (status == -1)
        {
        global->terminator_loading = 1; //indicate to main to wait until this function completes before restarting

        //printf("Termination Handler - rec0\n");
        clean_up(PID_rec0, "rec0");
        //printf("Termination Handler - dvr0\n");
        clean_up(PID_dvr0, "dvr0");
        //printf("Termination Handler - rec1\n");
        clean_up(PID_rec1, "rec1");
        //printf("Termination Handler - dvr1\n");
        clean_up(PID_dvr1, "dvr1");

        //printf("Termination Handler - rec0\n");
        clean_up(PID_rec2, "rec2");
        //printf("Termination Handler - dvr0\n");
        clean_up(PID_dvr2, "dvr2");
        //printf("Termination Handler - rec1\n");
        clean_up(PID_rec3, "rec3");
        //printf("Termination Handler - dvr1\n");
        clean_up(PID_dvr3, "dvr3");

        //printf("Termination Handler - rec0\n");
        clean_up(PID_rec4, "rec4");
        //printf("Termination Handler - dvr0\n");
        clean_up(PID_dvr4, "dvr4");
        //printf("Termination Handler - rec1\n");
        clean_up(PID_rec5, "rec5");
        //printf("Termination Handler - dvr1\n");
        clean_up(PID_dvr5, "dvr5");

        //printf("Termination Handler - rec0\n");
        clean_up(PID_rec6, "rec6");
        //printf("Termination Handler - dvr0\n");
        clean_up(PID_dvr6, "dvr6");
        //printf("Termination Handler - rec1\n");
        clean_up(PID_rec7, "rec7");
        //printf("Termination Handler - dvr1\n");
        clean_up(PID_dvr7, "dvr7");

        clean_up(PID_arc, "archive maintence");
        // WARNING: Program crashes if load cleanup isn't done last !!!
        //  ("Termination Handler - load\n");
        //clean_up(PID_man, "manage TVConfig"); - not needed since manage method exits upon calling this function
        clean_up(PID_load, "load");
        // ensure global->terminator_loading = 0; is called after this function returns
        }

    }

// Access TVConfigNew and check for new instructions for this hostname device. If found, execute changes and delete instruction
int check_config_changes(int show_message)
    {
    MYSQL *conn;
    MYSQL_RES *result;
    MYSQL_ROW row;
    int num_fields;
    int num_rows;
    int index = 0;

    // Connect to database, if connection fails exit with fail so load process will restart
    conn = mysql_init(NULL);
    if (!mysql_real_connect(conn, g_server, g_user, g_password, g_database, 0, NULL, 0))
        {
        fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
        sleep(5);
        exit(EXIT_FAILURE);
        }

    if (mysql_query(conn, "CALL dc.Get_TV_configNew()")) // call data from TV ConfigNew for new instructions
        {
        fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
        send_error("no_station", "dc.Get_TV_configNew failed in check_config_changes");
        }

    result = mysql_store_result(conn); // Rertrieve Select Query Data
    num_fields = mysql_num_fields(result);
    num_rows = mysql_num_rows(result);
        if (num_fields != 17)
        {
        printf(KRED "Incorrect number of fields in Remote TVConfig: Expected 17, got %d.\n" KNRM, num_fields);
        mysql_close(conn);
        return -1; //fail
        }
    if (num_rows > 0)
        {
        row = mysql_fetch_row(result);
        while (0 != strcmp(row[0], global->g_hostname) && num_rows > index) // Find device's row
            {
            index += 1;
            row = mysql_fetch_row(result);
            }

        if (0 == strcmp(row[0], global->g_hostname)) // If while loop exited with a match
            {

            char instruction_time_str[30];
            time_t sys_t, inst_t;
            struct tm tm = {0};

            sys_t = time(NULL);
            strcpy(instruction_time_str, row[1]);
            strptime(instruction_time_str, "%Y-%m-%d %H:%M:%S", &tm);
            inst_t = mktime(&tm);
            inst_t -= 3600; //for some reason the program reads the instruction one hour off
            // compare datetime with system time. if later, do nothing. if earlier, change vars
            if (sys_t > inst_t)
                {
                printf("Instruction Due for Execution.\n");
                printf("Loading New Remote Configuration:\n"); //Copy all config values into global vars
                // execute instruction, by updating global vars and deleting instruction from config file

                int NEW_g_mod = global->g_mod;   // 60 for 32 minute segments, 10 for 7 minute segments, 20 for 12 min segments. All of these have 2 minutes of overlap for the segments
                char NEW_g_market[10]; strcpy(NEW_g_market, global->g_market);    //1 for Denver, 2 for OSU
                char NEW_g_confile[100]; strcpy(NEW_g_confile, global->g_confile);   //Local channel configuration file
                char NEW_g_record_dir[100]; strcpy(NEW_g_record_dir, global->g_record_dir);              //Directory used by ffmpeg for recording
                //Archive directory for finished recordings /mnt/UUID or /media/henry/Videos
                char NEW_g_arch_dir[100]; strcpy(NEW_g_arch_dir, global->g_arch_dir);  // archive directory
                char NEW_g_mount[100]; strcpy(NEW_g_mount, global->g_mount);   // mount point on frontend server used to access archive dir on recording machine
                char NEW_g_preset[20]; strcpy(NEW_g_preset, global->g_preset);    // ffmpeg x264 preset that controls quality and size of mp4 vs processing time
                char NEW_g_size[10]; strcpy(NEW_g_size, global->g_size);
                int NEW_g_show_cmd = global->g_show_cmd;
                int NEW_g_Backup = global->g_Backup;  // 0 for dc.SRT21 or 1 for dc.SRT21b
                char NEW_Station1[30]; strcpy(NEW_Station1, global->Station1); // names for each of the 4 stations
                char NEW_Station2[30]; strcpy(NEW_Station2, global->Station2);
                char NEW_Station3[30]; strcpy(NEW_Station3, global->Station3);
                char NEW_Station4[30]; strcpy(NEW_Station4, global->Station4);

                // ignore g_version as it is constant

                NEW_g_mod = atoi(row[3]);

                strcpy(NEW_g_market, row[4]);

                strcpy(NEW_g_confile, row[5]);

                strcpy(NEW_g_record_dir, row[6]);

                strcpy(NEW_g_arch_dir, row[7]);

                strcpy(NEW_g_mount, row[8]);

                strcpy(NEW_g_preset, row[9]);

                strcpy(NEW_g_size, row[10]);

                NEW_g_show_cmd = atoi(row[11]);

                NEW_g_Backup = atoi(row[12]);

                if (row[13] != NULL)
                    {
                    strcpy(NEW_Station1, row[13]);
                    }
                if (row[14] != NULL)
                    {
                    strcpy(NEW_Station2, row[14]);
                    }
                if (row[15] != NULL)
                    {
                    strcpy(NEW_Station3, row[15]);
                    }
                if (row[16] != NULL)
                    {
                    strcpy(NEW_Station4, row[16]);
                    }
                mysql_free_result(result); // don't forget to do this
                while (mysql_next_result(conn) == 0) // if more results, remove them
                    {
                    MYSQL_RES *extra = mysql_store_result(conn);
                    if (extra) mysql_free_result(extra);
                    }

                printf(KNRM "Instruction read, deleting from database...\n");

                char set_arg[200];

                // copy all global config vars into the query
                strcpy(set_arg, "SET @Host_Name = '");
                strcat(set_arg, global->g_hostname);
                strcat(set_arg, "'");
                if (mysql_query(conn, set_arg))      // set argument
                    {
                    fprintf(stderr, KRED "Hostname: %s\n" KNRM, mysql_error(conn));
                    }

                strcpy(set_arg, "SET @Date_t = '");
                strcat(set_arg, instruction_time_str);
                strcat(set_arg, "'");
                if (mysql_query(conn, set_arg))      // set argument
                    {
                    fprintf(stderr, KRED "DateTime: %s\n" KNRM, mysql_error(conn));
                    }

                if (mysql_query(conn, "CALL dc.Delete_TVConfigNew(@Host_Name, @Date_t)"))      // set argument
                    {
                    fprintf(stderr, KRED "Call: %s\n" KNRM, mysql_error(conn));
                    }

                //check if the new stations are listed in the dvb_channel_Den.conf file before changing has_not_changed
                //check_new_stations method is defined above the prepare_station_archive
                //the method below still has some defects, hope the future teams can fix them
                //check_new_stations(NEW_Station1,NEW_Station2,NEW_Station3,NEW_Station4);

                int status = 0; //0 for success and no restart necessary

                if (global->g_mod != NEW_g_mod)
                    {
                    printf(KNRM "g_mod set to: %d\n", NEW_g_mod);
                    printf(KNRM "New mod value indicated, restarting backend... \n");
                    status = -1;
                    }

                if (strcmp(global->g_market, NEW_g_market))
                    {
                    printf(KNRM "g_market set to: %s\n", NEW_g_market);
                    printf(KNRM "Market value does not affect recordings yet.\n");
                    }

                if (strcmp(global->g_confile, NEW_g_confile))
                    {
                    printf(KNRM "g_confile set to: %s\n", NEW_g_confile);
                    printf(KNRM "New channel config file indicated, restarting backend...\n");
                    status = -1;
                    }

                if (strcmp(global->g_record_dir, NEW_g_record_dir))
                    {
                    printf(KNRM "g_record_dir set to: %s\n", NEW_g_record_dir);
                    printf(KNRM "New recording directory indicated, restarting backend...\n");
                    status = -1;
                    }

                if (strcmp(global->g_arch_dir, NEW_g_arch_dir))
                    {
                    printf(KNRM "g_arch_dir set to: %s\n", NEW_g_arch_dir);
                    printf(KNRM "New archive directory indicated, restarting backend...\n");
                    status = -1;
                    }

                if (strcmp(global->g_mount, NEW_g_mount))
                    {
                    printf(KNRM "g_mount set to: %s\n", NEW_g_mount);
                    printf(KNRM "New frontend mount specified. No action necessary.\n");
                    }

                if (strcmp(global->g_preset, NEW_g_preset))
                    {
                    printf(KNRM "g_preset set to: %s\n", NEW_g_preset);
                    printf(KNRM "New preset value indicated, restarting backend... \n");
                    status = -1;
                    }

                if (strcmp(global->g_size, NEW_g_size))
                    {
                    printf(KNRM "g_size set to: %s\n", NEW_g_size);
                    printf(KNRM "New size value indicated, restarting backend... \n");
                    status = -1;
                    }

                if (global->g_show_cmd != NEW_g_show_cmd)
                    {
                    printf(KNRM "g_show_cmd set to: %d\n", NEW_g_show_cmd);
                    printf(KNRM "New show_cmd flag specified. No action necessary.\n");
                    }

                if (global->g_Backup != NEW_g_Backup)
                    {
                    printf(KNRM "g_Backup set to: %d\n", NEW_g_Backup);
                    printf(KNRM "New Backup flag specified. No action necessary.\n");
                    }

                if (strcmp(global->Station1, NEW_Station1))
                    {
                    printf(KNRM "Station1 set to: %s\n", NEW_Station1);
                    printf(KNRM "New Station1 specified, restarting Station1...\n");
                        if (status != -1){//if any global variables are changed, restart the whole program
                        status += 1; //if certain stations could be reset
                        }
                        //status = -1;
                    }

                if (strcmp(global->Station2, NEW_Station2))
                    {
                    printf(KNRM "Station2 set to: %s\n", NEW_Station2);
                    printf(KNRM "New Station2 specified, restarting Station2...\n");
                        if (status != -1){
                         status += 10; //if certain stations could be reset
                        }
                        //status = -1;
                    }

                if (strcmp(global->Station3, NEW_Station3))
                    {
                    printf(KNRM "Station3 set to: %s\n", NEW_Station3);
                    printf(KNRM "New Station3 specified, restarting Station3...\n");
                        if (status != -1){
                        status += 100; //if certain stations could be reset
                        }
                        //status = -1;
                    }

                if (strcmp(global->Station4, NEW_Station4))
                    {
                    printf(KNRM "Station4 set to: %s\n", NEW_Station4);
                    printf(KNRM "New Station4 specified, restarting Station4...\n");
                        if (status != -1){
                        status += 1000; //if certain stations could be reset
                        }
                        //status = -1;
                    }


                global->config_has_not_changed = status; //indicate to mainProcess to execute the restart terminator if status != 0
                while(global->config_has_not_changed) //wait until main has executed the restart terminator before changing global config parameters
                    {
                    sleep(1);
                    }

                // set the global variables. while inefficient, doing this at the end avoids race conditions with other processes
                global->g_mod = NEW_g_mod;
                strcpy(global->g_market, NEW_g_market);
                strcpy(global->g_confile, NEW_g_confile);
                strcpy(global->g_record_dir, NEW_g_record_dir);
                strcpy(global->g_arch_dir, NEW_g_arch_dir);
                strcpy(global->g_mount, NEW_g_mount);
                strcpy(global->g_preset, NEW_g_preset);
                strcpy(global->g_size, NEW_g_size);
                global->g_show_cmd = NEW_g_show_cmd;
                global->g_Backup = NEW_g_Backup;



                strcpy(global->Station1, NEW_Station1);
                strcpy(global->Station2, NEW_Station2);
                strcpy(global->Station3, NEW_Station3);
                strcpy(global->Station4, NEW_Station4);

                printf("%s ",global->Station1);
                printf("%s ",global->Station2);
                printf("%s ",global->Station3);
                printf("%s ",global->Station4);


                global->terminator_loading = 0; //allow main() loop to continue

                mysql_close(conn);
                return status; // success, can use status for further logic if desired
                }
            else
                {
                if (show_message)
                    {
                    printf(KBLU "Instruction upcoming at: %s.\n" KNRM, instruction_time_str);
                    }
                mysql_free_result(result); // don't forget to do this
                mysql_close(conn);
                return 0; //empty success
                }
            }

        // if here, while loop exited by index > num_rows, thus without finding a matching hostname
        if (show_message)
            {
            printf(KNRM "No matching device names found in TVConfigNew.\n" KNRM);
            }
        mysql_free_result(result); // don't forget to do this
        mysql_close(conn);
        return 0; //empty success
        }

    // if here, num_rows is 0 or less
    if (show_message)
        {
        printf(KNRM "No entries found in TVConfigNew.\n" KNRM);
        }
    mysql_free_result(result); // don't forget to do this
    mysql_close(conn);
    return 0; //empty success
    }

    // updates this hostname's entry in TVConfig, displaying current loaded configuration
int update_remote_config()
    {
    MYSQL *conn;
    char set_arg[200];
    char int_to_str[50];

    conn = mysql_init(NULL);
    if (!mysql_real_connect(conn, g_server, g_user, g_password, g_database, 0, NULL, 0))
        {
        fprintf(stderr, KRED "%s\n" KNRM, mysql_error(conn));
        sleep(5);
        exit(EXIT_FAILURE);
        }

    // copy all global config vars into the query
    strcpy(set_arg, "SET @Host_Name = '");
    strcat(set_arg, global->g_hostname);
    strcat(set_arg, "'");
    if (mysql_query(conn, set_arg))      // set argument
        {
        fprintf(stderr, KRED "Hostname: %s\n" KNRM, mysql_error(conn));
        }

    strcpy(set_arg, "SET @Date_t = '");
    char time_str[30];
    time_t t = time(NULL);
    struct tm tm = *localtime(&t);
    strftime(time_str, sizeof(time_str), "%Y-%m-%d %H:%M:%S", &tm);
    strcat(set_arg, time_str);
    strcat(set_arg, "'");

    if (mysql_query(conn, set_arg))      // set argument
        {
        fprintf(stderr, KRED "DateTime: %s\n" KNRM, mysql_error(conn));
        }

    strcpy(set_arg, "SET @gVersion = '");
    strcat(set_arg, g_version);
    strcat(set_arg, "'");
    if (mysql_query(conn, set_arg))      // set argument
        {
        fprintf(stderr, KRED "Version: %s\n" KNRM, mysql_error(conn));
        }

    strcpy(set_arg, "SET @gMod = ");
    sprintf(int_to_str, "%d", global->g_mod);
    strcat(set_arg, int_to_str);
    if (mysql_query(conn, set_arg))      // set argument
        {
        fprintf(stderr, KRED "Mod: %s\n" KNRM, mysql_error(conn));
        }

    strcpy(set_arg, "SET @gMarket = '");
    strcat(set_arg, global->g_market);
    strcat(set_arg, "'");
    if (mysql_query(conn, set_arg))      // set argument
        {
        fprintf(stderr, KRED "Market: %s\n" KNRM, mysql_error(conn));
        }

    strcpy(set_arg, "SET @gConfile = '");
    strcat(set_arg, global->g_confile);
    strcat(set_arg, "'");
    if (mysql_query(conn, set_arg))      // set argument
        {
        fprintf(stderr, KRED "Confile: %s\n" KNRM, mysql_error(conn));
        }

    strcpy(set_arg, "SET @gRecord_dir = '");
    strcat(set_arg, global->g_record_dir);
    strcat(set_arg, "'");
    if (mysql_query(conn, set_arg))      // set argument
        {
        fprintf(stderr, KRED "Record_dir: %s\n" KNRM, mysql_error(conn));
        }

    strcpy(set_arg, "SET @gArch_dir = '");
    strcat(set_arg, global->g_arch_dir);
    strcat(set_arg, "'");
    if (mysql_query(conn, set_arg))      // set argument
        {
        fprintf(stderr, KRED "Arch_dir: %s\n" KNRM, mysql_error(conn));
        }

    strcpy(set_arg, "SET @g_mount = '");
    strcat(set_arg, global->g_mount);
    strcat(set_arg, "'");
    if (mysql_query(conn, set_arg))      // set argument
        {
        fprintf(stderr, KRED "Mount: %s\n" KNRM, mysql_error(conn));
        }

    strcpy(set_arg, "SET @gPreset = '");
    strcat(set_arg, global->g_preset);
    strcat(set_arg, "'");
    if (mysql_query(conn, set_arg))      // set argument
        {
        fprintf(stderr, KRED "Preset: %s\n" KNRM, mysql_error(conn));
        }

    strcpy(set_arg, "SET @gSize = '");
    strcat(set_arg, global->g_size);
    strcat(set_arg, "'");
    if (mysql_query(conn, set_arg))      // set argument
        {
        fprintf(stderr, KRED "Size: %s\n" KNRM, mysql_error(conn));
        }

    strcpy(set_arg, "SET @gShow_cmd = ");
    sprintf(int_to_str, "%d", global->g_show_cmd);
    strcat(set_arg, int_to_str);
    if (mysql_query(conn, set_arg))      // set argument
        {
        fprintf(stderr, KRED "Show_cmd: %s\n" KNRM, mysql_error(conn));
        }

    strcpy(set_arg, "SET @gBackup = ");
    sprintf(int_to_str, "%d", global->g_Backup);
    strcat(set_arg, int_to_str);
    if (mysql_query(conn, set_arg))      // set argument
        {
        fprintf(stderr, KRED "Backup: %s\n" KNRM, mysql_error(conn));
        }

    strcpy(set_arg, "SET @station_1 = '");
    strcat(set_arg, global->Station1);
    strcat(set_arg, "'");
    if (mysql_query(conn, set_arg))      // set argument
        {
        fprintf(stderr, KRED "S1: %s\n" KNRM, mysql_error(conn));
        }

    strcpy(set_arg, "SET @station_2 = '");
    strcat(set_arg, global->Station2);
    strcat(set_arg, "'");
    if (mysql_query(conn, set_arg))      // set argument
        {
        fprintf(stderr, KRED "S2: %s\n" KNRM, mysql_error(conn));
        }

    strcpy(set_arg, "SET @station_3 = '");
    strcat(set_arg, global->Station3);
    strcat(set_arg, "'");
    if (mysql_query(conn, set_arg))      // set argument
        {
        fprintf(stderr, KRED "S3: %s\n" KNRM, mysql_error(conn));
        }

    strcpy(set_arg, "SET @station_4 = '");
    strcat(set_arg, global->Station4);
    strcat(set_arg, "'");
    if (mysql_query(conn, set_arg))      // set argument
        {
        fprintf(stderr, KRED "S4: %s\n" KNRM, mysql_error(conn));
        }

    if (mysql_query(conn, "CALL dc.Update_TVConfig(@Host_Name, @Date_t, @gVersion, @gMod, @gMarket, @gConfile, @gRecord_dir, @gArch_dir, @g_mount, @gPreset, @gSize, @gShow_cmd, @gBackup, @station_1, @station_2, @station_3, @station_4)"))      // set argument
        {
        fprintf(stderr, KRED "Call: %s\n" KNRM, mysql_error(conn));
        }

    mysql_close(conn);
    return 0;
    }

int manage_TVconfig(pid_t *PID_man)
    {
    *PID_man = fork();
    printf(KNRM "***PID_man: %d\n", *PID_man);
    if(*PID_man < 0)
        {
        fprintf(stderr, KRED "Fork manage failed" KNRM);
        sleep(5);
        exit(EXIT_FAILURE);
        }
    else if(*PID_man == 0)   //********Begin update Child process*********
        {
        setpgid(0,0); //sets group_pid to PID so whole group can be killed

        int loop_count = 0;
        int show_cmd = 0;
        while(1)
            {
            loop_count++;
            show_cmd = loop_count/6; // show the output of check_config_changes every minute, not every 10 seconds to avoid cluttering terminal
            //1. look at DB for new instructions and change config if necessary
            int status = check_config_changes(show_cmd);

            //2. send current config status to database
            update_remote_config();

            if (show_cmd)
                {
                loop_count = 0;
                }
            if (status == -1)
                {
                exit(EXIT_SUCCESS); //if full reset, kill this process so terminator doesnt have to
                }
            sleep(10); // wait a bit, check again
            }
        exit(EXIT_SUCCESS);
        }
    return 0;
    }

// Connect to database, if connection fails, revert to local config file reading
int init_TVconfig()
    {
    gethostname(global->g_hostname, 100); // To be by used several functions such as send_error(), send_ass(), load()

    if(init_config_remote())
        {
        // If remote connection fails
        printf(KNRM "Falling back to hardcoded stations and local configuration\n" KNRM);

        // Ensure other global variables are initialized
        if (init_config_local())
            {
            // If local access fails
            fprintf(stderr, KRED "Failed to load configuration from DigiClips.conf\n" KNRM);
            send_error("no_config", "Failed to load DigiClips.conf in check_config_changes");
            sleep(5);
            exit(EXIT_FAILURE);
            }

        // Hardcode the four stations
        strcpy(global->Station1, "KCEC");
        strcpy(global->Station2, "KMGH");
        strcpy(global->Station3, "KTVD");
        strcpy(global->Station4, "KWGN");
        global->g_station_count = 4;

        // Log the hardcoded stations
        printf(KNRM "Loaded 4 hardcoded stations:\n");
        printf(KNRM "Station1: %s\n", global->Station1);
        printf(KNRM "Station2: %s\n", global->Station2);
        printf(KNRM "Station3: %s\n", global->Station3);
        printf(KNRM "Station4: %s\n", global->Station4);

        printf(KNRM "Using local configuration for recording\n" KNRM);
        return 0; // Indicate success with hardcoded stations and local config

        }

    check_config_changes(1); // immediately check for updated instructions so program does not have to restart if they exist

    return 0;
    }

//check if the new stations are listed inside the dvb_channel_Den.conf file
//void check_new_stations(char newStation1[], char newStation2[], char newStation3[], char newStation4[])
//{
//
//// Make sure configuration file has needed stations
//FILE *chan_conf_stream;
//ssize_t chan_conf_read;
//char *chan_conf_line = NULL;
//size_t chan_conf_len = 0;
//int found1 = 0;
//int found2 = 0;
//int found3 = 0;
//int found4 = 0;
//
//chan_conf_stream = fopen(global->g_confile, "r");
//if (chan_conf_stream == NULL)
//    {
//    printf(KRED "Error: couldn't find %s" KNRM, global->g_confile);
//    exit(EXIT_FAILURE);
//    }
//
//// Mark a station not found (=1) if the argv representing it is not found in conf file
//// Accessing argv[#] that doesn't exist will cause seg fault, so check argc
//while ((chan_conf_read = getline(&chan_conf_line, &chan_conf_len, chan_conf_stream)) != -1) //-1 eof
//    {
//    if(strstr(chan_conf_line, newStation1) == NULL)
//        {
//        found1 = 1;
//        printf(KRED "Error: %s not found in conf file" KNRM, newStation1);
//        }
//    if(strstr(chan_conf_line, newStation2) == NULL)
//        {
//        found2 = 1;
//        printf(KRED "Error: %s not found in conf file" KNRM, newStation2);
//        }
//    if(strstr(chan_conf_line, newStation3) == NULL)
//        {
//        found3 = 1;
//        printf(KRED "Error: %s not found in conf file" KNRM, newStation3);
//        }
//    if(strstr(chan_conf_line, newStation4) == NULL)
//        {
//        found4 = 1;
//        printf(KRED "Error: %s not found in conf file" KNRM, newStation4);
//        }
//    }
//
//
//if(found1 == 1|| found2 == 1 || found3 == 1|| found4 == 1)   // If any station not found in the conf file quit
//    {
//    sleep(5);
//    exit(EXIT_FAILURE);
//    }
//
//free(chan_conf_line);
//fclose(chan_conf_stream);
//
//}

//prepare the pathnames for new videos captured from new stations, then new videos can be moved into correct folders in Archive
void prepare_station_archive(int index, GlobalParams *global, char *archive_dir,char *mount_dir,char *mk_arch_dir)
{
    char *station = NULL;
    DIR *dir;

    switch(index) {
        case 1: station = global->Station1; break;
        case 2: station = global->Station2; break;
        case 3: station = global->Station3; break;
        case 4: station = global->Station4; break;
        default:
            fprintf(stderr, "Invalid station index: %d\n", index);
            return;
    }

    strcpy(archive_dir, global->g_arch_dir);
    strcat(archive_dir, "/");
    strcat(archive_dir, station);

    strcpy(mount_dir, global->g_mount);
    strcat(mount_dir, "/");
    strcat(mount_dir, station);

    strcpy(mk_arch_dir, archive_dir);

    dir = opendir(mk_arch_dir);
    if (dir) {
        printf(KNRM "archive directory: %s\n", mk_arch_dir);
        closedir(dir);
    } else if (errno == ENOENT) {
        if (mkdir(mk_arch_dir, 0777) != 0) {
            perror("channel archive mkdir");
        } else {
            printf(KNRM "New channel archive directory: %s\n", mk_arch_dir);
        }
    } else {
        perror("opendir");
        exit(EXIT_FAILURE);
    }
}


int mainProcess()
{
// some code has been moved to new main


//station names are no longer specified through the command line
/*
if(argc < 2)
    {
    printf(KRED "Error: Missing args: station names to monitor\n" KNRM);
    exit(EXIT_FAILURE);
    }

if(argc > 5)
    {
    printf(KRED "Error: Too many stations: only 1st 4 will be monitored\n" KNRM);
    }
*/

int answer = 0;
char pathname[100];

struct dirent *ep;
DIR *dir = opendir(global->g_record_dir);
if(dir)
    {
    // ask if user wants to empty recording dir
     printf(KNRM "Delete all files including .mp4, .vtt & .ass in the record dir? y/n: ");
     if(global->skip_prompts == 1)
        {
        answer = 89;
        printf("y\n");
        }
     else
        {
        answer = getchar();
        while(answer != '\n' && getchar() != '\n');     // flushes input buffer so next getchar() will work correctly
        }
     if(answer == 89 || answer == 121)    //If user enters Y or y at console
        {
        //printf("%d", answer);
        if(dir != NULL)
            {
            while((ep = readdir(dir)) != NULL) // Loop thru all files & directories in g_arch_dir
                {
                // Skip . or .. or .Trash-1000 or lost+found directories
                if(ep->d_name[0] == '.' || strcmp("lost+found", ep->d_name) == 0)
                    {
                    continue;
                    }
                strcpy(pathname, global->g_record_dir);
                strcat(pathname, "/");
                strcat(pathname, ep->d_name);
                //printf("remove %s\n", pathname);
                remove(pathname);
                }
            }
        }
    closedir(dir);  // the directory exixts
    }
else if(ENOENT == errno)
    {
    printf(KRED "Can't procede, missing recording directory: %s\n" KNRM, global->g_record_dir);
    exit(EXIT_FAILURE);
    }
else
    {
    perror("open g_record_dir");
    exit(EXIT_FAILURE);
    }

//exit(EXIT_SUCCESS);

FILE *pid_stream;
ssize_t pid_read;
char *pid_line = NULL;
size_t pid_len = 0;
char pid_zap_str[40];
char *pid_zap_ptr;

answer = 0;

// Finds all PID's of dvbv5-zap's running and puts these into pid.txt for removal
if(system("pidof 'dvbv5-zap' > pid.txt") == 0)
    {
    pid_stream = fopen("pid.txt", "r");
    if (pid_stream == NULL)
        {
        perror("fopen(pid.txt)");
        exit(EXIT_FAILURE);
        }
    if((pid_read = getline(&pid_line, &pid_len, pid_stream)) != -1) //-1 eof
        {
        strcpy(pid_zap_str, pid_line);
        printf(KNRM "Adapters already in use. Pids: %s", pid_zap_str);
        printf(KNRM "Do you want to kill these processes? y/n: ");
        if(global->skip_prompts == 1)
            {
            answer = 89;
            printf("y\n");
            }
        else
            {
            answer = getchar();
            while(answer != '\n' && getchar() != '\n');     // flushes input buffer so next getchar() will work correctly
            }
        if(answer == 89 || answer == 121)    //If user enters Y or y at console
            {

            pid_zap_ptr = strtok(pid_zap_str, " ");
            while(pid_zap_ptr != NULL)
                {
                //printf("%s\n", pid_zap_ptr);
                clean_up(atoi(pid_zap_ptr), "kill dvbv5-zap");
                pid_zap_ptr = strtok(NULL, " ");
                }
            }
        }
    free(pid_line);
    fclose(pid_stream);
    }


//exit(EXIT_SUCCESS);


//station names are no longer specified through the command line
/*
switch(argc)
    {
    case 2:
        printf(KNRM "Begin setup to monitor: %s\n", argv[1]);
        g_station_count = 1;
        break;
    case 3:
        printf(KNRM "Begin setup to monitor: %s, %s\n", argv[1], argv[2]);
        g_station_count = 2;
        break;
    case 4:
        printf(KNRM "Begin setup to monitor: %s, %s, %s\n", argv[1], argv[2], argv[3]);
        g_station_count = 3;
        break;
    case 5:
        printf(KNRM "Begin setup to monitor: %s, %s, %s, %s\n", argv[1], argv[2], argv[3], argv[4]);
        g_station_count = 4;
        break;  // Break will be needed if any more stations are added
    }
*/
global->g_station_count = 0;
if (global->Station1[0] != '\0')
    {
    global->g_station_count++;
    if (global->Station2[0] != '\0')
        {
        global->g_station_count++;
        if (global->Station3[0] != '\0')
            {
            global->g_station_count++;
            if (global->Station4[0] != '\0')
                {
                global->g_station_count++;
                }
            }
        }
    }
switch(global->g_station_count)
    {
    case 0:
        printf(KRED "No station names given, exiting...\n" KNRM);
        exit(EXIT_FAILURE);
    case 1:
        printf(KNRM "Begin setup to monitor: %s\n", global->Station1);
    case 2:
        printf(KNRM "Begin setup to monitor: %s, %s\n", global->Station1, global->Station2);
    case 3:
        printf(KNRM "Begin setup to monitor: %s, %s, %s\n", global->Station1, global->Station2, global->Station3);
    case 4:
        printf(KNRM "Begin setup to monitor: %s, %s, %s, %s\n", global->Station1, global->Station2, global->Station3, global->Station4);
    }


// Make sure configuration file has needed stations
FILE *chan_conf_stream;
ssize_t chan_conf_read;
char *chan_conf_line = NULL;
size_t chan_conf_len = 0;
int found1 = 0;
int found2 = 0;
int found3 = 0;
int found4 = 0;
int do_exit = 0;

chan_conf_stream = fopen(global->g_confile, "r");
if (chan_conf_stream == NULL)
    {
    printf(KRED "Error: couldn't find %s" KNRM, global->g_confile);
    exit(EXIT_FAILURE);
    }

// Mark a station found (=1) if the argv representing it is found in conf file
// Accessing argv[#] that doesn't exist will cause seg fault, so check argc
while ((chan_conf_read = getline(&chan_conf_line, &chan_conf_len, chan_conf_stream)) != -1) //-1 eof
    {
    if(strstr(chan_conf_line, global->Station1) != NULL)
        {
        found1 = 1;
        }
    if(strstr(chan_conf_line, global->Station2) != NULL)
        {
        found2 = 1;
        }
    if(strstr(chan_conf_line, global->Station3) != NULL)
        {
        found3 = 1;
        }
    if(strstr(chan_conf_line, global->Station4) != NULL)
        {
        found4 = 1;
        }
    }

// Swap to backup stations to prevent crashes on input typos
if(!found1)
    {
    printf(KRED "Error: %s not found in conf file" KNRM, global->Station1);
    printf(KGRN "Swapping Station 1 to Backup '%s'\n" KNRM, BACKUP_STATION_1);
    strcpy(global->Station1, BACKUP_STATION_1);
    }
if(global->g_station_count > 1 && !found2)
    {
    printf(KRED "Error: %s not found in conf file" KNRM, global->Station2);
    printf(KGRN "Swapping Station 2 to Backup '%s'\n" KNRM, BACKUP_STATION_2);
    strcpy(global->Station2, BACKUP_STATION_2);
    }
if(global->g_station_count > 2 && !found3)
    {
    printf(KRED "Error: %s not found in conf file" KNRM, global->Station3);
    printf(KGRN "Swapping Station 3 to Backup '%s'\n" KNRM, BACKUP_STATION_3);
    strcpy(global->Station3, BACKUP_STATION_3);
    }
if(global->g_station_count > 3 && !found4)
    {
    printf(KRED "Error: %s not found in conf file" KNRM, global->Station4);
    printf(KGRN "Swapping Station 4 to Backup '%s'\n" KNRM, BACKUP_STATION_4);
    strcpy(global->Station4, BACKUP_STATION_4);
    }

free(chan_conf_line);
fclose(chan_conf_stream);

//TODO: check for archive read/write permissions using access()?

dir = opendir(global->g_arch_dir);
if(dir)
    {
    closedir(dir);  // the directory exixts
    }
else if(ENOENT == errno)
    {
    printf(KRED "Can't procede, missing archive directory: %s\n" KNRM, global->g_arch_dir);
    exit(EXIT_FAILURE);
    }
else
    {
    perror("open_archive_dir");
    exit(EXIT_FAILURE);
    }

char archive_dir1[100];     // Will need to be changed for diff stations
char archive_dir2[100];     // Will need to be changed for diff stations
char archive_dir3[100];     // Will need to be changed for diff stations
char archive_dir4[100];     // Will need to be changed for diff stations
char mount1[100];     // Will need to be changed for diff stations
char mount2[100];     // Will need to be changed for diff stations
char mount3[100];     // Will need to be changed for diff stations
char mount4[100];     // Will need to be changed for diff stations
char mk_arch_dir[100];      // can't use archive_dir1 because it has ''

for(int i = 0; i < global->g_station_count; i++)
    {
    switch(i)   // Build archive & mount directory names for each station to be used by load
        {
        case 0:
            //memset(&archive_dir1[0], '\0', 100);
            strcpy(archive_dir1, global->g_arch_dir);
            strcat(archive_dir1, "/");
            strcat(archive_dir1, global->Station1);
            //memset(&mount1[0], '\0', 100);
            strcpy(mount1, global->g_mount);
            strcat(mount1, "/");
            strcat(mount1, global->Station1);
            //memset(&mk_arch_dir[0], '\0', 100);
            strcpy(mk_arch_dir, global->g_arch_dir);
            strcat(mk_arch_dir, "/");
            strcat(mk_arch_dir, global->Station1);
            break;
        case 1:
            //memset(&archive_dir2[0], '\0', 100);
            strcpy(archive_dir2, global->g_arch_dir);
            strcat(archive_dir2, "/");
            strcat(archive_dir2, global->Station2);
            //memset(&mount2[0], '\0', 100);
            strcpy(mount2, global->g_mount);
            strcat(mount2, "/");
            strcat(mount2, global->Station2);
            //memset(&mk_arch_dir[0], '\0', 100);
            strcpy(mk_arch_dir, global->g_arch_dir);
            strcat(mk_arch_dir, "/");
            strcat(mk_arch_dir, global->Station2);
            break;
        case 2:
            //memset(&archive_dir3[0], '\0', 100);
            strcpy(archive_dir3, global->g_arch_dir);
            strcat(archive_dir3, "/");
            strcat(archive_dir3, global->Station3);
            //memset(&mount3[0], '\0', 100);
            strcpy(mount3, global->g_mount);
            strcat(mount3, "/");
            strcat(mount3, global->Station3);
            //memset(&mk_arch_dir[0], '\0', 100);
            strcpy(mk_arch_dir, global->g_arch_dir);
            strcat(mk_arch_dir, "/");
            strcat(mk_arch_dir, global->Station3);
            break;
        case 3:
            //memset(&archive_dir4[0], '\0', 100);
            strcpy(archive_dir4, global->g_arch_dir);
            strcat(archive_dir4, "/");
            strcat(archive_dir4, global->Station4);
            //memset(&mount4[0], '\0', 100);
            strcpy(mount4, global->g_mount);
            strcat(mount4, "/");
            strcat(mount4, global->Station4);
            //memset(&mk_arch_dir[0], '\0', 100);
            strcpy(mk_arch_dir, global->g_arch_dir);
            strcat(mk_arch_dir, "/");
            strcat(mk_arch_dir, global->Station4);
            break;  // break needed if more stations added
        }

    dir = opendir(mk_arch_dir);
    if(dir)
        {
        printf(KNRM "archive directory: %s\n", mk_arch_dir);
        closedir(dir);  // the directory exixts
        }
    else if(ENOENT == errno)
        {
        if(mkdir(mk_arch_dir, 0777) != 0)
            {
            perror("channel archive mkdir");
            }
        else
            {
            printf(KNRM "New channel archive directory: %s\n", mk_arch_dir);
            }
        }
    else
        {
        perror("opendir3");
        exit(EXIT_FAILURE);
        }
    }


int dvr0_start = 1;     // dvr0_start is true 1st time in while loop
int rec0_start = 1;     // rec0_start is true 1st time in while loop
int dvr1_start = 1;     // dvr1_start is true 1st time in while loop
int rec1_start = 1;     // rec1_start is true 1st time in while loop
int dvr2_start = 1;     // dvr2_start is true 1st time in while loop
int rec2_start = 1;     // rec2_start is true 1st time in while loop
int dvr3_start = 1;     // dvr3_start is true 1st time in while loop
int rec3_start = 1;     // rec3_start is true 1st time in while loop
int dvr4_start = 1;     // dvr4_start is true 1st time in while loop
int rec4_start = 1;     // rec4_start is true 1st time in while loop
int dvr5_start = 1;     // dvr5_start is true 1st time in while loop
int rec5_start = 1;     // rec5_start is true 1st time in while loop
int dvr6_start = 1;     // dvr6_start is true 1st time in while loop
int rec6_start = 1;     // rec6_start is true 1st time in while loop
int dvr7_start = 1;     // dvr7_start is true 1st time in while loop
int rec7_start = 1;     // rec7_start is true 1st time in while loop
int man_start = 1;      // man_start is true 1st time in while loop
int load_start = 1;     // load_start is true 1st time in while loop
int arc_start = 1;      // arc_start is true 1st time in while loop
int loop_count = 0;

while(1)
    {
    //used for only resetting changed stations
    int status = global->config_has_not_changed;
    global->config_has_not_changed = 0;
        // Archive maintence to keep Archive from filling up
    //****************archive_maint child process******************
    if(arc_start)
        {
        archive_maint(&PID_arc);
        }



    if (status % 2 != 0 && status != -1){
    dvr0_start = 1;  //assert_rec_process and assert_dvr_process will set them be 0
    rec0_start = 1;
    dvr1_start = 1;
    rec1_start = 1;
    prepare_station_archive(1,global,archive_dir1,mount1,mk_arch_dir);
   }
//   else if (status != 0 && status != -1){
//    rec0_start = 1;
//    }
    // 1st station
    //****************Open dvr0 child process******************
    if(dvr0_start)
        {
        open_dvr("0", global->Station1, &PID_dvr0);
        }

    //****************Open rec0 child process******************
    if(rec0_start)
        {
        sleep(2);   // Allow time for dvr to setup
        record_station("0", dvr0_start, global->Station1, &PID_rec0);
        }

    //****************Open dvr1 child process******************
    if(dvr1_start)
        {
        open_dvr("1", global->Station1, &PID_dvr1);
        }

    //****************Open rec1 child process******************
    if(rec1_start)
        {
        sleep(2);   // Allow time for dvr to setup
        record_station("1", dvr1_start, global->Station1, &PID_rec1);
        }



    if (status / 10 % 2 != 0 && status != -1)
    {
    dvr2_start = 1;  //assert_rec_process and assert_dvr_process will set them be 0
    rec2_start = 1;
    dvr3_start = 1;
    rec3_start = 1;
    prepare_station_archive(2,global,archive_dir2,mount2,mk_arch_dir);
    }

    // 2nd station
    //****************Open dvr2 child process******************
    if(dvr2_start && (global->g_station_count > 1))    // at least 2 station args
        {
        open_dvr("2", global->Station2, &PID_dvr2);
        }

    //****************Open rec2 child process******************
    if(rec2_start && (global->g_station_count > 1))
        {
        sleep(2);   // Allow time for dvr to setup
        record_station("2", dvr2_start, global->Station2, &PID_rec2);
        }

    //****************Open dvr3 child process******************
    if(dvr3_start && (global->g_station_count > 1))
        {
        open_dvr("3", global->Station2, &PID_dvr3);
        }

    //****************Open rec3 child process******************
    if(rec3_start && (global->g_station_count > 1))
        {
        sleep(2);   // Allow time for dvr to setup
        record_station("3", dvr3_start, global->Station2, &PID_rec3);
        }



    if (status / 100 % 2 != 0 && status != -1)
    {
    dvr4_start = 1;  //assert_rec_process and assert_dvr_process will set them be 0
    rec4_start = 1;
    dvr5_start = 1;
    rec5_start = 1;
    prepare_station_archive(3,global,archive_dir3,mount3,mk_arch_dir);
    }
    // 3rd station
    //****************Open dvr4 child process******************
    if(dvr4_start && (global->g_station_count > 2))    // 3 station args
        {
        open_dvr("4", global->Station3, &PID_dvr4);
        }

    //****************Open rec4 child process******************
    if(rec4_start && (global->g_station_count > 2))
        {
        sleep(2);   // Allow time for dvr to setup
        record_station("4", dvr4_start, global->Station3, &PID_rec4);
        }

    //****************Open dvr5 child process******************
    if(dvr5_start && (global->g_station_count > 2))
        {
        open_dvr("5", global->Station3, &PID_dvr5);
        }

    //****************Open rec5 child process******************
    if(rec5_start && (global->g_station_count > 2))
        {
        sleep(2);   // Allow time for dvr to setup
        record_station("5", dvr5_start, global->Station3, &PID_rec5);
        }



    if (status / 1000 % 2 != 0 && status != -1)
    {
    dvr6_start = 1;  //assert_rec_process and assert_dvr_process will set them be 0
    rec6_start = 1;
    dvr7_start = 1;
    rec7_start = 1;
    prepare_station_archive(4,global,archive_dir4,mount4,mk_arch_dir);
    }
    // 4th station
    //****************Open dvr6 child process******************
    if(dvr6_start && (global->g_station_count > 3))    // 4 station args
        {
        open_dvr("6", global->Station4, &PID_dvr6);
        }

    //****************Open rec6 child process******************
    if(rec6_start && (global->g_station_count > 3))
        {
        sleep(2);   // Allow time for dvr to setup
        record_station("6", dvr6_start, global->Station4, &PID_rec6);
        }

    //****************Open dvr7 child process******************
    if(dvr7_start && (global->g_station_count > 3))
        {
        open_dvr("7", global->Station4, &PID_dvr7);
        }

    //****************Open rec7 child process******************
    if(rec7_start && (global->g_station_count > 3))
        {
        sleep(2);   // Allow time for dvr to setup
        record_station("7", dvr7_start, global->Station4, &PID_rec7);
        }



       // Update function to accept new instructions from DB
    //*************manage_TVconfig child process***************
    if(man_start)
        {
        manage_TVconfig(&PID_man); // begin asynchronous update process
        }

    //****************Load database process******************
    if(load_start)
        {
        // *******load database and move files************
        // va_list sounded a little too scary so:
        switch(global->g_station_count)
            {
            case 1:
                load_Arc_DB(global->Station1, "", "", "", archive_dir1,  archive_dir2, archive_dir3, archive_dir4, mount1, mount2, mount3, mount4);
                break;
            case 2:
                load_Arc_DB(global->Station1, global->Station2, "", "", archive_dir1,  archive_dir2, archive_dir3, archive_dir4, mount1, mount2, mount3, mount4);
                break;
            case 3:
                load_Arc_DB(global->Station1, global->Station2, global->Station3, "", archive_dir1,  archive_dir2, archive_dir3, archive_dir4, mount1, mount2, mount3, mount4);
                break;
            case 4:
                load_Arc_DB(global->Station1, global->Station2, global->Station3, global->Station4, archive_dir1,  archive_dir2, archive_dir3, archive_dir4, mount1, mount2, mount3, mount4);
                break;
            }
        }

// ********Begin Parent process (dc_backend)*********

//printf("Parent Starts\n");
    sleep(4);   // Time for processes to start and loop timing delay
    loop_count += 1;

    assert_rec_process(PID_arc, "a", &loop_count, &arc_start);  // assert for rec also works for Archive Maint

    assert_rec_process(PID_rec0, "r0", &loop_count, &rec0_start);

    assert_dvr_process(PID_dvr0, PID_rec0, "d0","r0", &loop_count, &dvr0_start, &rec0_start);

    assert_rec_process(PID_rec1, "r1", &loop_count, &rec1_start);

    assert_dvr_process(PID_dvr1, PID_rec1, "d1","r1", &loop_count, &dvr1_start, &rec1_start);

    if(global->g_station_count > 1)   // at least 2 stations
        {
        assert_rec_process(PID_rec2, "r2", &loop_count, &rec2_start);

        assert_dvr_process(PID_dvr2, PID_rec2, "d2","r2", &loop_count, &dvr2_start, &rec2_start);

        assert_rec_process(PID_rec3, "r3", &loop_count, &rec3_start);

        assert_dvr_process(PID_dvr3, PID_rec3, "d3","r3", &loop_count, &dvr3_start, &rec3_start);
        }

    if(global->g_station_count > 2)    // at least 3 stations
        {
        assert_rec_process(PID_rec4, "r4", &loop_count, &rec4_start);

        assert_dvr_process(PID_dvr4, PID_rec4, "d4","r4", &loop_count, &dvr4_start, &rec4_start);

        assert_rec_process(PID_rec5, "r5", &loop_count, &rec5_start);

        assert_dvr_process(PID_dvr5, PID_rec5, "d5","r5", &loop_count, &dvr5_start, &rec5_start);
        }

    if(global->g_station_count > 3)    // at least 4 stations
        {
        assert_rec_process(PID_rec6, "r6", &loop_count, &rec6_start);

        assert_dvr_process(PID_dvr6, PID_rec6, "d6","r6", &loop_count, &dvr6_start, &rec6_start);

        assert_rec_process(PID_rec7, "r7", &loop_count, &rec7_start);

        assert_dvr_process(PID_dvr7, PID_rec7, "d7","r7", &loop_count, &dvr7_start, &rec7_start);
        }

    assert_rec_process(PID_man, "m", &loop_count, &man_start);

    assert_rec_process(PID_load, "ld", &loop_count, &load_start);   // assert for rec also works for load

    if(loop_count >= 10)
        {
        printf(KNRM "%s\n", g_version);
        loop_count = 0;
        }

    if(global->config_has_not_changed) //if config variables have altered, this contains that signal
        {
        restart_main_terminator(global->config_has_not_changed); //restart processes based on this signal given by check_config_changes
        if(global->config_has_not_changed == -1) //complete restart signal
            {
            global->config_has_not_changed = 0;
            break; //end while()
            }
        }

    }   // end main while()


return 0;
}   //end main



/*
main.c
dc_backend(char *station)   with up to 4 stations

Sets up and tunes in requested TV station, then records them as .mp4 an .ass, then sends .ass lines
to a mysql database and then moves the .ass and .mp4 to an archive disk
*/
int main()
{

printf(KNRM "DigiClips Backend Version %s\n", g_version);

//printf("Argument 1 is %s \n", argv[1]);

// This doesnt work in 17.10 (getlogin() returns NULL)
/*if(strcmp(getlogin(), "henry") != 0)
    {
    printf(KRED "Error: Must be logged in as henry to use dc_backend\n" KNRM);
    exit(EXIT_FAILURE);
    }*/

if(geteuid() == 0)
    {
    // Tell user to run app as root, then exit.
    printf(KRED "Error: Don't run as root or su\n" KNRM);
    exit(EXIT_FAILURE);
    }

/* Register termination signal handler for SIGINT, SIGHUP, SIGTERM */
/* Setup the structure to specify the new action */

struct sigaction new_action, old_action;
new_action.sa_handler = termination_handler;
sigemptyset(&new_action.sa_mask);
new_action.sa_flags = 0;

sigaction(SIGINT, NULL, &old_action);
if(old_action.sa_handler != SIG_IGN)
    {
    sigaction(SIGINT, &new_action, NULL);
    }
sigaction(SIGHUP, NULL, &old_action);
if(old_action.sa_handler != SIG_IGN)
    {
    sigaction(SIGHUP, &new_action, NULL);
    }
    sigaction(SIGTERM, NULL, &old_action);
if(old_action.sa_handler != SIG_IGN)
    {
    sigaction(SIGTERM, &new_action, NULL);
    }


init_shared_memory(); // Setup global variables

if(init_TVconfig() != 0)
    {
    printf(KRED "Error: Unable to load any configuration.\n" KNRM);
    exit(EXIT_FAILURE);
    }

int answer = 0;
// ask if user wants to empty recording dir
printf(KNRM "Do you wish to skip all further prompts and automatically delete excess videos in the record directory and adapter PIDs already in use? ");
printf("This will prevent the program from getting stuck at these prompts in the future in the event of a program restart. y/n: ");
answer = getchar();
if(answer == 89 || answer == 121)    //If user enters Y or y at console
    {
    global->skip_prompts = 1;
    }
while(answer != '\n' && getchar() != '\n');     // flushes input buffer so next getchar() will work correctly

// call mainProcess, the old main function that handles the setup and execution
while(1)
    {
    while(global->terminator_loading)
        {
        sleep(5); //wait for the restart_main_terminator to complete killing unused processes
        }
    mainProcess();
    }

exit(EXIT_SUCCESS); //end main
}
