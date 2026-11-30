/*
 * Created by Nicklaus Bertich on 11/18/26.
 */


/*
 *  Header Files
 */
#include <iostream>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/shm.h>
#include <csignal>
#include <sched.h>
#include <sys/msg.h>
#include <deque>
#include <cmath>
using namespace std;


/*
 *  Function Prototypes
 */
void help();
int* createSharedMemory();
double incrementClock(int&, int&);
void deleteEntry(int);
void launchUser(double, int, int, int, int);
void fillTable(pid_t, int, int);
void printTable(int, int);
void handler(int);
void printQueues();
void blockProcess(int, int, int);
void unblockProcess(int, int);
void normalizeTime(int&, int&);
void printToFile(char []);
int findProcessIndex(int);
void pageMiss(int, int, int, int, int);
void pageHit(int, int, int, int, int, int);
int frameReplacement();
void printMemoryLayout();
void printPageTables();


/*
 *  Define the Process Control Table
 */
struct PCB {
    bool occupied;          //Boolean whether the spot is taken or not
    pid_t pid;              //Process id number
    int startSeconds;       //Simulated seconds of when the process starts... Estimate
    int startNano;          //Simulated nanoseconds of when the process starts.. Estimate
    int eventWaitSec;       //Simulated seconds until the process becomes unblocked
    int eventWaitNano;      //Simulated nanoseconds until the process becomes unblocked
    int blocked;            //Boolean whether the process is blocked or not
    int pageTable[32];      //Holds the page table of a process
};


/*
 * Define the frame table for the system
 */
struct FrameTable {
    int occupied;           //Boolean whether the frame in memory is taken or not
    pid_t pid;              //Process id number who holds the frame
    int page;               //Page of process that is in this frame
    bool dirtyBit;          //Bit flag to determine if frame had been modified since being loaded in RAM
    int LRUs;               //Timestamp of sec when page was last referenced
    int LRUn;               //Timestamp of nano when page was last referenced
};


/*
 * Define what a message buffer is for OSS
 */
#define PERMS 0644
typedef struct msgbuffer {
    long mtype;
    int intData;
    int readWrite;
} msgbuffer;


/*
 *  Global Variables
 */
//Change the normal clock increment value here!!
const int CLOCKINCREMENT = 10e6; //10,000,000 nanoseconds
const int MAXLINES = 10000; //Max allowable lines for log output
const int PAGEREAD = 14e6;  //Block process for 14ms when a simple page fault occurs
const int PAGEWRITE = 28e6; //Block process for 28ms when a page fault occurs and a write is required

bool verbose = false;       //Whether verbose was set as a command line option or not
msgbuffer sndbuf;           //Send buffer for OSS
msgbuffer rcvbuf;           //Receive buffer for OSS
PCB processTable[20];       //Creates an array of process table entries
FrameTable frameTable[64];  //Creates an array of frame table entries
int shm_id = -1;            //Shared memory id
int* CLOCK = nullptr;       //System clock pointer
string filename;            //The log file name variable
int msqid;                  //ID of the message
FILE* outputFile;           //Pointer to the log file
deque<int> readyQ;          //Ready queue that holds the PID of ready to run processes
int blocked[20];            //Array of blocked queue processes. Holds the PID
int logLines = 0;           //Hold the number of log lines
int runningProcesses = 0;   //Current number of processes running
char buffer[1024];

//Statistical counters
int pageHits = 0;
int pageMisses = 0;
int memoryReads = 0;
int memoryWrites = 0;
int dirtyBitFlip = 0;

int main(int argc, char* argv[]) {
    //Used to hold and parse the command line arguments
    int option, proc = 0, simul = 0;
    double lifeTime = 0.0, iter = 0.0;
    int ITERATION = 0;


    /*
     *  Turn on alarm handler and set up alarm call
     */
    signal(SIGALRM, handler);
    signal(SIGINT, handler);
    alarm(1);


    /*
     *  Parse the command line arguments (-h -n -s -t -i -f)
     */
    //Check if no arguments are provided
    if (argc == 1) {
        printf("Use option -h for assistance\n");
        printf("Running oss with default arguments...\n");
    }

    while ((option = getopt(argc, argv, "hn:s:t:i:f:v")) != -1) {
        switch (option) {
        case 'h':
            help();
            return 0;
            break;
        case 'n':
            proc = stoi(optarg);
            break;
        case 's':
            simul = stoi(optarg);
            break;
        case 't':
            lifeTime = stod(optarg);
            break;
        case 'i':
            iter = stod(optarg);
            break;
        case 'f':
            filename = optarg;
            break;
        case 'v':
            verbose = true;
            break;
        default:
            printf("Use option -h for assistance\n");
            return 1;
            break;
        }
    }


    /*
     *  Input Validation
     */
    if (proc < 1 || proc > 20) {
        //Must be ran with a minimum of 1 process. Must not be ran with more than 20 processes.
        printf("WARNING! The number of processes must be between 1 and 20\n");
        proc = 1;
    }
    if (simul < 1 || simul > 18) {
        //Must be ran with at least 1 process simultaneously. Must not be ran with more than 18 simultaneously.
        printf("WARNING! The number of simultaneous processes must be between 1 and 18\n");
        simul = 1;
    }
    if (lifeTime <= 0 || lifeTime > 20) {
        //Each user must for a positive amount of time. No user can run for more than 20 seconds.
        printf("WARNING! The lifetime of a single user must be greater than 0s and no more than 20s\n");
        lifeTime = 0.5;
    }
    if (iter <= 0 || iter >= 1) {
        //Interval has to be positive. Must be less than 1 second
        printf("WARNING! The launch interval of a user process must be greater than 0s and no more than 1s\n");
        iter = 0.2;
    }
    if (filename.empty()) {
        //No filename was provided
        printf("WARNING! No log file name was specified... Using default filename 'output.txt'\n");
        filename = "output.txt";
    }

    //Specified interval translated to nanoseconds
    ITERATION = static_cast<int>(iter * 1e9);

    /*
     *  Print starting parameters
     */
    cout << "OSS starting... \tPID: " << getpid() << "\tPPID: " << getppid() << endl;
    cout << "Called with:" << endl;
    cout << "-n " << proc << endl;
    cout << "-s " << simul << endl;
    cout << "-t " << lifeTime << endl;
    cout << "-i " << iter << endl;
    cout << "-f " << filename.c_str() << endl;
    cout << "-v " << (verbose ? "True" : "False") << endl << endl;


    /*
     * Get a chunk of shared memory, initialize the clock, and open the file
     */
    CLOCK = createSharedMemory();
    int* sec = &CLOCK[0];
    int* nano = &CLOCK[1];
    *sec = *nano = 0;
    outputFile = fopen(filename.c_str(), "w");


    /*
     * Set-up the message queue for OSS
     */
    key_t key;
    system("touch msgq.txt");

    //Get a key for our message queue
    if ((key = ftok("msgq.txt", 1)) == -1) {
        printf("Parent:... Error in ftok\n");
        handler(SIGTERM);
    }

    //Create our message queue
    if ((msqid = msgget(key, PERMS | IPC_CREAT)) == -1) {
        printf("Parent:... Error in msgget\n");
        handler(SIGTERM);
    }
    printf("OSS has created the message queue\n\n");


    /*
     *  Initially launch the limit number of processes
     */
    int total = 0;  //Total number of processes that have launched
    int nextLaunchS = *sec;
    int nextLaunchN = *nano + ITERATION;
    normalizeTime(nextLaunchS, nextLaunchN);

    //Launch the first user and fill and print PCB
    launchUser(lifeTime, *sec, *nano, nextLaunchS, nextLaunchN);
    incrementClock(*sec, *nano);
    runningProcesses++;
    total++;

    //Continue launching until simul is reached abiding by the specified interval period
    while (runningProcesses < simul && total < proc) {
        incrementClock(*sec, *nano);

        if (*sec > nextLaunchS || *sec == nextLaunchS && *nano >= nextLaunchN) {
            //Update next launch window
            nextLaunchN += ITERATION;
            normalizeTime(nextLaunchS, nextLaunchN);

            launchUser(lifeTime, *sec, *nano, nextLaunchS, nextLaunchN);
            incrementClock(*sec, *nano);
            runningProcesses++;
            total++;

        }
    }


    /*
     *  Continue to loop until until theres no more users to launch and all users have expired
     */
    int printProcessTableS = *sec;          //Hold seconds of when to print process table
    int printProcessTableN = *nano + 500e6; //Hold nanoseconds of when to print process table
    int id = 0;                             //Hold the process id of next user to send message to
    int index = 0;                          //Hold the process table index of a PID
    int pageNumber = 0;                     //Hold the page number to be accessed
    normalizeTime(printProcessTableS, printProcessTableN);


    while (total < proc || runningProcesses > 0) {
        //Determine if a new user should be launched abiding by the rules
        if (runningProcesses < simul && total < proc) {
            if (*sec > nextLaunchS || *sec == nextLaunchS && *nano >= nextLaunchN) {
                //Update next launch window
                nextLaunchN += ITERATION;
                normalizeTime(nextLaunchS, nextLaunchN);

                launchUser(lifeTime, *sec, *nano, nextLaunchS, nextLaunchN);
                incrementClock(*sec, *nano);
                runningProcesses++;
                total++;

            }
        }


        //Determine if any blocked process should be changed to ready
        unblockProcess(*sec, *nano);


        //Check if there is a process ready to run
        if (!readyQ.empty()) {
            //Take from front of queue
            id = readyQ.front();
            readyQ.pop_front();
        }


        //There exists a process ready to run
        if (id != 0) {
            //Send a message to the user process
            sndbuf.mtype = id;
            sndbuf.intData = 0;
            sndbuf.readWrite = 0;
            snprintf(buffer, sizeof(buffer), "\nOSS: Dispatching process %d at time %d:%d\n", id, *sec, *nano);
            printToFile(buffer);
            if (msgsnd(msqid, &sndbuf, sizeof(msgbuffer) - sizeof(long), 0) == -1) {
                printf("OSS failed to send message to user %d!\n", id);
                handler(SIGTERM);
            }


            //Receive a message from the user process
            if (msgrcv(msqid, &rcvbuf, sizeof(msgbuffer) - sizeof(long), getpid(), 0) == -1) {
                printf("OSS failed to receive message from user %d!\n", id);
                handler(SIGTERM);
            }


            //Dissect the message from the user process
            if (rcvbuf.intData == -1) {     //User process is going to terminate
                snprintf(buffer, sizeof(buffer), "OSS: User %d is planning to terminate\n", id);
                printToFile(buffer);
                deleteEntry(id);
            } else {    //User process is performing a memory operation
                if (rcvbuf.readWrite == 0) {
                    snprintf(buffer, sizeof(buffer), "OSS: User %d requesting read of address %d at time %d:%d\n",
                        id, rcvbuf.intData, *sec, *nano);
                    printToFile(buffer);

                    memoryReads++;
                }
                else {
                    snprintf(buffer, sizeof(buffer), "OSS: User %d requesting write of address %d at time %d:%d\n",
                        id, rcvbuf.intData, *sec, *nano);
                    printToFile(buffer);

                    memoryWrites++;
                }


                //Determine if page is mapped or not
                pageNumber = static_cast<int>(floor(rcvbuf.intData / 1000));
                index = findProcessIndex(id);
                if (processTable[index].pageTable[pageNumber] == -1)    //Page is not currently mapped
                    pageMiss(id, *sec, *nano, pageNumber, rcvbuf.readWrite);
                else   //Page is currently mapped
                    pageHit(id, *sec, *nano, processTable[index].pageTable[pageNumber],
                        rcvbuf.intData, rcvbuf.readWrite);
            }


            //Reset id and index for next pass
            id = 0;
            index = 0;
        }


        //Increment the clock
        incrementClock(*sec, *nano);


        //Output process table, queues, page tables, and frame table every half second of simulated time
        if (*sec > printProcessTableS || *sec == printProcessTableS && *nano >= printProcessTableN) {
            printTable(*sec, *nano);
            printQueues();
            printMemoryLayout();

            //Update next time interval
            printProcessTableN += 500e6;
            normalizeTime(printProcessTableS, printProcessTableN);
        }
    }


    /*
     *  Check if process table and queues are truly empty
     */
    bool tableFlag = false;
    for (auto& i : processTable)
        if (i.occupied)
            tableFlag = true;
    if (tableFlag) {
        printf("Process table is not empty!\n");
        printTable(*sec, *nano);
        handler(SIGTERM);
    }
    if (!readyQ.empty()) {
        printf("Queues are not empty!\n");
        printQueues();
        handler(SIGTERM);
    }


    /*
     *  Print final summary and statistics
     */
    snprintf(buffer, sizeof(buffer), "\nOSS Terminating... \tPID: %d\tPPID: %d\n", getpid(), getppid());
    printToFile(buffer);
    printf("%s\n", buffer);

    printf("%d user(s) were launched and terminated\n", total);

    double pageFaultPercent = static_cast<double>(pageMisses)/ (pageMisses + pageHits) * 100.0;
    snprintf(buffer, sizeof(buffer),
             "\n---------- Final Statistics ----------\n"
             "Page Faults:           %d\n"
             "Page Hits:             %d\n"
             "Page Fault Percentage: %.2f%%\n"
             "Memory Reads:          %d\n"
             "Memory Writes:         %d\n"
             "DirtyBit Flipped:      %d\n",
             pageMisses, pageHits, pageFaultPercent,
             memoryReads, memoryWrites, dirtyBitFlip);

    printToFile(buffer);
    printf("%s", buffer);

    /*
     *  End of program
     */
    fclose(outputFile);
    shmdt(CLOCK);
    CLOCK = nullptr;
    shmctl(shm_id, IPC_RMID, nullptr);
    if (msgctl(msqid, IPC_RMID, nullptr) == -1) {
        printf("msgctl to get rid of queue in parent failed\n");
        exit(1);
    }
    return 0;
}


/*
 *  Function to print the entirety of the process table
 */
void printTable(int s, int ns) {
    char multiBuffer[10000];//The buffer used to write into
    int len;                //Used along with the buffer

    len = snprintf(multiBuffer, sizeof(multiBuffer),
                   "\nOSS PID: %d\t"
                   "SysClockSecs: %d\t"
                   "SysClockNano: %03d,%03d,%03d\n",
                   getpid(), s, ns / 1000000, ns / 1000 % 1000, ns % 1000);

    len += snprintf(multiBuffer + len, sizeof(multiBuffer) - len, "---------- Process Table ----------\n"
                    "%-2s    %-7s    %-12s    %-12s    %-15s    %-15s    %-15s\n",
                    "#", "PID", "StartS(est)", "StartN(est)", "EventWaitS(est)",
                    "EventWaitN(est)", "Blocked");

    for (int i = 0; i < 20; i++) {
        if (processTable[i].occupied) {
            len += snprintf(multiBuffer + len, sizeof(multiBuffer) - len,
                            "%-2d    %-7d    %-12d    %-12d    %-15d    %-15d    %-15s\n",
                            i, processTable[i].pid, processTable[i].startSeconds, processTable[i].startNano,
                            processTable[i].eventWaitSec, processTable[i].eventWaitNano,
                            processTable[i].blocked == false ? "No" : "Yes");
        }
    }
    len += snprintf(multiBuffer + len, sizeof(multiBuffer) - len, "\n");
    write(STDOUT_FILENO, multiBuffer, len);
    printToFile(multiBuffer);
}


/*
 *  Function to fill the Process Control Block table
 */
void fillTable(pid_t ID, int startS, int startN) {
    //Find the first available process table slot
    int index = 0;

    while (processTable[index].occupied == true)
        index++;

    //Put information into first available process table slot
    processTable[index].occupied = true;
    processTable[index].pid = ID;
    processTable[index].startSeconds = startS;
    processTable[index].startNano = startN;

    processTable[index].eventWaitSec = 0;
    processTable[index].eventWaitNano = 0;

    processTable[index].blocked = false;

    for (int & i : processTable[index].pageTable)
        i = -1;
}


/*
 *  Function that prints a helpful reminder of how to run this program
 */
void help() {
    printf("The acceptable options and arguments are: \n");
    printf("-h   \t    -> Displays this help message\n");
    printf("-n ##\t    -> Specify the total number of processes to launch\n");
    printf("-s ##\t    -> Specify the number of processes that can be running simultaneously\n");
    printf("-t ##.##    -> Specify how long (in seconds) each user process run for\n");
    printf("-i 00.##    -> Specify the minimum interval between user launches\n");
    printf("-f   \t    -> Specify the file name to send OSS output\n");
    printf("-v   \t    -> Enable verbose resource logging\n\n");
    printf("EXAMPLE USE CASE: \t ./oss -n 5 -s 2 -t 2.5 -i 0.4 -f output.txt [-v]\n");
}


/*
 *  Function to create a shared section of memory to be used by oss and user processes
 */
int* createSharedMemory() {
    const int BUFF_SZ = sizeof(int) * 2;

    int shm_key = ftok("oss.cpp", 0);
    if (shm_key == -1) {
        printf("Parent:... Error in ftok\n");
        exit(1);
    }

    shm_id = shmget(shm_key, BUFF_SZ, 0700 | IPC_CREAT);
    if (shm_id == -1) {
        printf("Parent:... Error in shmget\n");
        exit(1);
    }

    int* clock = (int*)shmat(shm_id, nullptr, 0);
    if (clock == nullptr) {
        printf("Parent:... Error in shmat\n");
        exit(1);
    }

    return clock;
}


/*
 *  Function to increment the clock
 */
double incrementClock(int& seconds, int& nanoseconds) {
    nanoseconds += CLOCKINCREMENT;

    normalizeTime(seconds, nanoseconds);

    return seconds + nanoseconds / 1e9;
}


/*
 *  Function to delete an entry in the process table
 */
void deleteEntry(int id) {
    //Wait for user process to terminate
    waitpid(id, nullptr, 0);

    int index = findProcessIndex(id);

    //Clear/free the PCB slot
    processTable[index].occupied = false;
    processTable[index].pid = 0;
    processTable[index].startSeconds = 0;
    processTable[index].startNano = 0;
    processTable[index].eventWaitSec = 0;
    processTable[index].eventWaitNano = 0;
    processTable[index].blocked = false;

    //Clear the processes saved frames from main memory
    for (auto& i : frameTable) {
        if (i.pid == id) {
            i.occupied = false;
            i.pid = 0;
            i.dirtyBit = false;
            i.page = 0;
            i.LRUs = 0;
            i.LRUn = 0;
        }
    }

    runningProcesses--;
}


/*
 *  Function to launch a user process
 */
void launchUser(double lifeTime, int seconds, int nanoseconds, int nextS, int nextN) {
    int len = 0; //Used along with buffer

    int lifeSeconds = static_cast<int>(lifeTime);
    int lifeNanoseconds = static_cast<int>((lifeTime - lifeSeconds) * 1e9);

    //Fork the oss process into a new user process
    pid_t userpid = fork();

    if (userpid == 0) {
        const string arg0 = "./user";
        const string arg1 = to_string(lifeSeconds);
        const string arg2 = to_string(lifeNanoseconds);

        execlp(arg0.c_str(), arg0.c_str(), arg1.c_str(), arg2.c_str(), (char*)nullptr);
    }
    else if (userpid > 0) {
        //Attempt to get the parent to yield the cpu
        sched_yield();
    }
    else {
        cout << stderr << "\tExec failed, terminating..." << endl;
        handler(SIGTERM);
    }

    //Each newly launched process gets put into the ready queue
    len = snprintf(buffer, sizeof(buffer), "\nOSS: Generating process %d and placing it in ready queue at time %d:%d\n",
                   userpid, seconds, nanoseconds);
    len += snprintf(buffer + len, sizeof(buffer) - len, "OSS: OSS spent %dns launching a new process\n",
                    CLOCKINCREMENT);
    len += snprintf(buffer + len, sizeof(buffer) - len, "OSS: Next launch time is after %d:%d\n",
                    nextS, nextN);
    printToFile(buffer);
    readyQ.push_back(userpid);

    fillTable(userpid, seconds, nanoseconds);
    printQueues();
    printTable(seconds, nanoseconds);
}


/*
 *  Function to kill all user processes in the process table and free up shared memory
 */
void handler(int sig) {
    printf("\n\n*** Process Termination ***\n");

    //Send kill signal to all users in the process table
    for (auto& i : processTable)
        if (i.occupied)
            kill(i.pid, sig);

    //Free up the shared memory
    shmdt(CLOCK);
    CLOCK = nullptr;
    shmctl(shm_id, IPC_RMID, nullptr);

    //Get rid of message queue
    if (msgctl(msqid, IPC_RMID, nullptr) == -1)
        printf("msgctl to get rid of queue in parent failed\n");

    //Close the log file
    fclose(outputFile);

    exit(1);
}


/*
 *  Function to print the queue and the blocked list
 */
void printQueues() {
    int len; //Used along with the buffer

    len = snprintf(buffer, sizeof(buffer), "\nOSS: q0[");
    for (int i : readyQ) {
        len += snprintf(buffer + len, sizeof(buffer) - len, "%d,", i);
    }

    len += snprintf(buffer + len, sizeof(buffer) - len, "]\tblocked[");
    for (int i : blocked) {
        if (i != 0)
            len += snprintf(buffer + len, sizeof(buffer) - len, "%d,", i);
    }

    len += snprintf(buffer + len, sizeof(buffer) - len, "]\n");

    printToFile(buffer);
}


/*
 *  Function to update process table for a blocked process
 */
void blockProcess(int id, int s, int n) {
    //Find the index of the PID entry in the process table
    int index = findProcessIndex(id);

    processTable[index].blocked = true;
    processTable[index].eventWaitSec = s;
    processTable[index].eventWaitNano = n;

    //Put blocked process into the blocked "queue"
    blocked[index] = id;
}


/*
 *  Function to go through process table and and unblock processes that need to be unblocked
 *  1 ==> unblock | 0 ==> remain blocked
 */
void unblockProcess(int s, int n) {
    //A process will only become unblocked when the clock has surpassed its event time
    for (auto& i: processTable) {
        if (i.occupied && i.blocked) {
            if (s > i.eventWaitSec || s == i.eventWaitSec && n >= i.eventWaitNano) {

                i.blocked = false;
                i.eventWaitSec = 0;
                i.eventWaitNano = 0;

                //Remove process from blocked "queue"
                blocked[findProcessIndex(i.pid)] = 0;

                //Place back into ready queue
                readyQ.push_back(i.pid);

            }
        }
    }
}


/*
 * Function to normalize time when nanoseconds reaches/exceeds 1,000,000,000
 */
void normalizeTime(int& s, int& n) {
    if (n >= 1e9) {
        n -= 1e9;
        s++;
    }
}


/*
 * Function to print OSS output to log until maximum length is achieved
 */
void printToFile(char b[]) {
    for (int i = 0; b[i] != '\0'; i++) {
        if (logLines >= MAXLINES)
            return;

        fputc(b[i], outputFile);

        if (b[i] == '\n')
            logLines++;
    }
}


/*
 * Function to find index of a PID in the process table
 */
int findProcessIndex(int id) {
    for (int i = 0; i < 20; i++) {
        if (processTable[i].occupied && processTable[i].pid == id)
            return i;
    }

    printf("Error: PID %d not found in process table\n", id);
    handler(SIGTERM);
    exit(1);
}


/*
 * Function to print memory layout of system
 */
void printMemoryLayout() {
    int len;                //Used along with the buffer
    char multiBuffer[10000]; //The buffer used to write into
    int j = 0;

    len = snprintf(multiBuffer, sizeof(multiBuffer),
        "\n----------Current memory layout----------\n");

    len += snprintf(multiBuffer + len, sizeof(multiBuffer) - len,
        "%-8s    %-8s    %-6s    %-7s    %-4s    %-4s    %-9s\n",
        "", "Occupied", "Dirty?", "Process", "Page", "LRUs", "LRUn");

    for (auto i : frameTable) {
        len += snprintf(multiBuffer + len, sizeof(multiBuffer) - len,
            "%-5s %-2d    %-8s    %-6s    %-7d    %-4d    %-4d    %-9d\n",
            "Frame", j++, i.occupied == 1 ? "Yes" : "No", i.dirtyBit == 1 ? "Yes" : "No", i.pid, i.page, i.LRUs, i.LRUn);
    }

    len += snprintf(multiBuffer + len, sizeof(multiBuffer) - len,"\n");

    printToFile(multiBuffer);
    printPageTables();
}


/*
 * Function to print page table of each process
 */
void printPageTables() {
    int len = 0;            //Used along with the buffer
    char multiBuffer[4600]; //The buffer used to write into

    for (auto i : processTable) {
        if (i.occupied) {
            len += snprintf(multiBuffer + len, sizeof(multiBuffer) - len,"PID %d page table: [", i.pid);

            for (int k : i.pageTable)
                len += snprintf(multiBuffer + len, sizeof(multiBuffer) - len, "%d, ", k);

            len += snprintf(multiBuffer + len, sizeof(multiBuffer) - len,"]\n");
        }
    }

    if (multiBuffer[0] == '\0')
        len += snprintf(multiBuffer + len, sizeof(multiBuffer) - len,"No active page tables\n");

    printToFile(multiBuffer);
}


/*
 * Function for page miss routine
 */
void pageMiss(int id, int s, int n, int p, int rw) {
    int frameIndex = 0;
    int processIndex = findProcessIndex(id);
    int len = 0;
    int blockS = s;
    int blockN = n;

    //Determine if there exists a free frame
    bool free = false;
    for (int i = 63; i >= 0; i--) {
        if (!frameTable[i].occupied) {
            frameIndex = i;
            free = true;
        }
    }

    if (free) {
        //There exists a free frame in main memory
        frameTable[frameIndex].occupied = true;
        frameTable[frameIndex].pid = id;
        frameTable[frameIndex].dirtyBit = false;
        frameTable[frameIndex].LRUs = s;
        frameTable[frameIndex].LRUn = n;
        frameTable[frameIndex].page = p;

        processTable[processIndex].pageTable[p] = frameIndex;

        //Determine when process will become unblocked
        blockN += PAGEREAD;
        normalizeTime(blockS, blockN);

        len = snprintf(buffer, sizeof(buffer),"OSS: Page %d is not in a frame...Page fault!!\n", p);
        len += snprintf(buffer + len, sizeof(buffer) - len,
            "OSS: Frame %d is empty... Blocking process %d for 14ms until %d:%d to load page\n",
            frameIndex, id, blockS, blockN);

        printToFile(buffer);
        blockProcess(id, blockS, blockN);

        if (rw == 1) {
            frameTable[frameIndex].dirtyBit = true;
            dirtyBitFlip++;
        }

    } else {
        //There doesn't exist a free frame in main memory

        //Determine the frame to swap out
        frameIndex = frameReplacement();

        //Check if secondary storage write operation is needed
        if (frameTable[frameIndex].dirtyBit) {
            blockN += PAGEWRITE;
            normalizeTime(blockS, blockN);

            len += snprintf(buffer + len, sizeof(buffer) - len,
            "OSS: There doesn't exist a free frame... Dirty bit of frame %d set... \n"
            "Blocking process %d for 28ms until %d:%d to save and load pages\n",
            frameIndex, id, blockS, blockN);

            len += snprintf(buffer + len, sizeof(buffer) - len,
            "OSS: Saving frame %d and swapping in user %d page %d\n",frameIndex, id, p);
        } else {
            blockN += PAGEREAD;
            normalizeTime(blockS, blockN);

            len += snprintf(buffer + len, sizeof(buffer) - len,
            "OSS: There doesn't exist a free frame... Blocking process %d for 14ms until %d:%d to load page\n",
            id, blockS, blockN);

            len += snprintf(buffer + len, sizeof(buffer) - len,
            "OSS: Clearing frame %d and swapping in user %d page %d\n",frameIndex, id, p);
        }

        //Move new page into frame table
        frameTable[frameIndex].dirtyBit = false;
        frameTable[frameIndex].pid = id;
        frameTable[frameIndex].page = p;
        frameTable[frameIndex].LRUs = s;
        frameTable[frameIndex].LRUn = n;

        printToFile(buffer);
        blockProcess(id, blockS, blockN);
    }

    if (verbose)
        printMemoryLayout();
    pageMisses++;
}


/*
 *  Function for page hit routine
 */
void pageHit(int id, int s, int n, int f, int a, int rw) {
    snprintf(buffer, sizeof(buffer),"OSS: Address %d resides in frame %d, giving data to user %d at time %d:%d\n",
        a, f, id, s, n);
    printToFile(buffer);

    frameTable[f].LRUs = s;
    frameTable[f].LRUn = n;

    if (rw == 1) {
        frameTable[f].dirtyBit = true;
        dirtyBitFlip++;
    }

    //Put user process back into ready queue
    readyQ.push_back(id);

    pageHits++;
}


/*
 *  Function to determine the least recently used frame in the frame table
 */
int frameReplacement() {
    int frameIndex = 0;

    //Run through frame table and find least recently used frame
    for (int i = 0; i < 64; i++) {
        if (frameTable[frameIndex].LRUs > frameTable[i].LRUs ||
            frameTable[frameIndex].LRUs == frameTable[i].LRUs && frameTable[frameIndex].LRUn >= frameTable[i].LRUn)
            frameIndex = i;
    }

    return frameIndex;
}