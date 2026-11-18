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
#include "resources.h"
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
void blockProcess(int, int, int, int);
int unblockProcess();
void printResources();
void handleDeadlock(int);
void deadlockDetectionAlgorithm(int, int);
int selectVictim(int [], int, int);
void normalizeTime(int&, int&);
void printToFile(char []);
int findProcessIndex(int);
void recordGrant();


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
    int resourcesAllocated[5]; //Current resources a process holds
    int requestedResource;  //What resource a process is currently waiting for
};


/*
 * Define what a message buffer is for OSS
 */
#define PERMS 0644
typedef struct msgbuffer {
    long mtype;
    int intData;
} msgbuffer;


/*
 *  Global Variables
 */
//Change the normal clock increment value here!!
const int CLOCKINCREMENT = 10e6; //10,000,000 nanoseconds
const int MAXLINES = 10000;

bool verbose = false;   //Whether verbose was set as a command line option or not
msgbuffer sndbuf;       //Send buffer for OSS
msgbuffer rcvbuf;       //Receive buffer for OSS
PCB processTable[20];   //Creates an array of process tables
int shm_id = -1;        //Shared memory id
int* CLOCK = nullptr;   //System clock pointer
string filename;        //The log file name variable
int msqid;              //ID of the message
FILE* outputFile;       //Pointer to the log file
deque<int> readyQ;      //Ready queue that holds the PID of ready to run processes
int blocked[20];        //Array of blocked queue processes. Holds the PID
int logLines = 0;       //Hold the number of log lines
char buffer[1024];
int runningProcesses = 0; //Current number of processes running
int RESOURCES[5] = {MAXRESOURCES, MAXRESOURCES, MAXRESOURCES, MAXRESOURCES, MAXRESOURCES};

//Statistical counters
int totalRequests = 0;
int immediateGrants = 0;
int deadlockChecks = 0;
int deadlockKills = 0;
int grantedRequests = 0;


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
    alarm(5);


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
        proc = 1;
    }
    if (simul < 1 || simul > 18) {
        //Must be ran with at least 1 process simultaneously. Must not be ran with more than 18 simultaneously.
        simul = 1;
    }
    if (lifeTime <= 0 || lifeTime > 20) {
        //Each user must for a positive amount of time. No user can run for more than 20 seconds.
        lifeTime = 0.5;
    }
    if (iter <= 0 || iter >= 1) {
        //Interval has to be positive. Must be less than 1 second
        iter = 0.2;
    }
    if (filename.empty()) {
        //No filename was provided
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
    incrementClock(*sec, *nano);
    launchUser(lifeTime, *sec, *nano, nextLaunchS, nextLaunchN);
    runningProcesses++;
    total++;

    //Continue launching until simul is reached abiding by the specified interval period
    while (runningProcesses < simul && total < proc) {
        incrementClock(*sec, *nano);

        if (*sec > nextLaunchS || *sec == nextLaunchS && *nano >= nextLaunchN) {
            //Update next launch window
            nextLaunchN += ITERATION;
            normalizeTime(nextLaunchS, nextLaunchN);

            incrementClock(*sec, *nano);
            launchUser(lifeTime, *sec, *nano, nextLaunchS, nextLaunchN);
            runningProcesses++;
            total++;

        }
    }


    /*
     *  Continue to loop until until theres no more users to launch and all users have expired
     */
    int printProcessTableS = *sec;          //Hold seconds of when to print process table
    int printProcessTableN = *nano + 500e6; //Hold nanoseconds of when to print process table
    int deadlockDetection = 1;              //Hold the next time to run deadlock detection
    int id = 0;                             //Hold the process id of next user to send message to
    int index = 0;                          //Hold the process table index of a PID
    normalizeTime(printProcessTableS, printProcessTableN);


    while (total < proc || runningProcesses > 0) {
        //Determine if a new user should be launched abiding by the rules
        if (runningProcesses < simul && total < proc) {
            if (*sec > nextLaunchS || *sec == nextLaunchS && *nano >= nextLaunchN) {
                incrementClock(*sec, *nano);

                //Update next launch window
                nextLaunchN += ITERATION;
                normalizeTime(nextLaunchS, nextLaunchN);

                launchUser(lifeTime, *sec, *nano, nextLaunchS, nextLaunchN);
                runningProcesses++;
                total++;

            }
        }


        //Determine if any blocked process should be changed to ready
        unblockProcess();


        //Increment the clock
        incrementClock(*sec, *nano);


        //Check if there is a process ready to run
        if (!readyQ.empty()) {
            id = readyQ.front();
            readyQ.pop_front();
        }
        else
            deadlockDetectionAlgorithm(*sec, *nano);


        //There exists a process ready to run
        if (id != 0) {
            //Send a message to the user process
            sndbuf.mtype = id;
            sndbuf.intData = 0;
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


            //OSS determines what the user sent back
            if (rcvbuf.intData == 0) {
                //User is going to terminate
                snprintf(buffer, sizeof(buffer), "OSS: User %d is planning to terminate\n", id);
                printToFile(buffer);
                printf("User %d is planning to terminate\n", id);

                waitpid(id, nullptr, 0);
                deleteEntry(id);

                printQueues();
                printTable(*sec, *nano);
            }
            else if (rcvbuf.intData > 0) {
                //User is requesting a resource
                totalRequests++;

                snprintf(buffer, sizeof(buffer), "OSS: User %d is requesting resource R%d\n", id, rcvbuf.intData);
                printToFile(buffer);

                if (RESOURCES[rcvbuf.intData - 1] == 0) {
                    //Resource is not available

                    blockProcess(id, *sec, *nano, rcvbuf.intData);

                    snprintf(buffer, sizeof(buffer), "OSS: Resource R%d not available... Blocking "
                        "process %d at time %d:%d\n", rcvbuf.intData, id, *sec, *nano);
                    printToFile(buffer);
                    if (verbose)
                        printQueues();
                }
                else {
                    //Resource is available
                    immediateGrants++;
                    snprintf(buffer, sizeof(buffer), "OSS: User %d is being granted resource R%d\n", id, rcvbuf.intData);
                    printToFile(buffer);

                    //Update global resources
                    RESOURCES[abs(rcvbuf.intData) - 1]--;

                    //Update PCB resources
                    index = findProcessIndex(id);
                    processTable[index].resourcesAllocated[abs(rcvbuf.intData) - 1]++;

                    //Place user back into queue
                    readyQ.push_back(id);

                    recordGrant();
                }
            }
            else {
                //User is releasing a resource

                //Update global resources
                RESOURCES[abs(rcvbuf.intData) - 1]++;

                //Update PCB resources
                index = findProcessIndex(id);
                processTable[index].resourcesAllocated[abs(rcvbuf.intData) - 1]--;

                //Place user back into queue
                readyQ.push_back(id);

                snprintf(buffer, sizeof(buffer), "OSS: User %d is releasing resource R%d\n", id, -rcvbuf.intData);
                printToFile(buffer);
                if (verbose)
                    printResources();
            }


            //Reset id and index for next pass
            id = 0;
            index = 0;
        }


        //Increment the clock
        incrementClock(*sec, *nano);


        //Output process table, queues, and resources every half second of simulated time
        if (*sec > printProcessTableS || *sec == printProcessTableS && *nano >= printProcessTableN) {
            printTable(*sec, *nano);
            printQueues();
            printResources();

            //Update next time interval
            printProcessTableN += 500e6;
            normalizeTime(printProcessTableS, printProcessTableN);
        }


        //Run deadlock detection every second of simulated time
         if (*sec >= deadlockDetection) {
             deadlockDetectionAlgorithm(*sec, *nano);

             //Update next time interval
             deadlockDetection++;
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
        handler(SIGTERM);
    }
    if (!readyQ.empty()) {
        printf("Queues are not empty!\n");
        handler(SIGTERM);
    }


    /*
     *  Print final summary and statistics
     */
    snprintf(buffer, sizeof(buffer), "\nOSS Terminating... \tPID: %d\tPPID: %d\n", getpid(), getppid());
    printToFile(buffer);
    printf("\nOSS Terminating... \tPID: %d\tPPID: %d\n", getpid(), getppid());
    printf("%d user(s) were launched and terminated\n", total);

    double immediatePercentage = 0.0;
    if (totalRequests > 0)
        immediatePercentage = static_cast<double>(immediateGrants) / totalRequests * 100.0;

    snprintf(buffer, sizeof(buffer),
             "\n---------- Final Statistics ----------\n"
             "Total resource requests: %d\n"
             "Immediately granted: %d\n"
             "Immediate grant percentage: %.2f%%\n"
             "Deadlock detection runs: %d\n"
             "Processes terminated for deadlock: %d\n",
             totalRequests, immediateGrants, immediatePercentage,
             deadlockChecks, deadlockKills);

    printf("%s", buffer);
    printToFile(buffer);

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
    int len; //Used along with the buffer
    char multiBuffer[4600]; //The buffer used to write into

    len = snprintf(multiBuffer, sizeof(multiBuffer),
                   "\nOSS PID: %d\t"
                   "SysClockSecs: %d\t"
                   "SysClockNano: %03d,%03d,%03d\n",
                   getpid(), s, ns / 1000000, ns / 1000 % 1000, ns % 1000);

    len += snprintf(multiBuffer + len, sizeof(multiBuffer) - len, "---------- Process Table ----------\n"
                    "%-2s    %-7s    %-11s    %-12s    %-15s    %-15s    %-15s    %-7s    %-7s\n",
                    "#", "PID", "StartS(est)", "StartN(est)", "EventWaitS(est)",
                    "EventWaitN(est)", "Resources Held", "Blocked", "Request");

    for (int i = 0; i < 20; i++) {
        if (processTable[i].occupied) {
            len += snprintf(multiBuffer + len, sizeof(multiBuffer) - len,
                            "%-2d    %-7d    %-11d    %-12d    %-15d    %-15d    ",
                            i, processTable[i].pid, processTable[i].startSeconds, processTable[i].startNano,
                            processTable[i].eventWaitSec, processTable[i].eventWaitNano);

            for (int j : processTable[i].resourcesAllocated) {
                len += snprintf(multiBuffer + len, sizeof(multiBuffer) - len,
                                "%d  ", j);
            }

            len += snprintf(multiBuffer + len, sizeof(multiBuffer) - len,
                            "    %-7d    %-7d\n",
                            processTable[i].blocked, processTable[i].requestedResource);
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

    for (int& i : processTable[index].resourcesAllocated)
        i = 0;

    processTable[index].requestedResource = 0;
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
    int index = findProcessIndex(id);

    //Clear/free the PCB slot
    processTable[index].occupied = false;
    processTable[index].pid = 0;
    processTable[index].startSeconds = 0;
    processTable[index].startNano = 0;
    processTable[index].eventWaitSec = 0;
    processTable[index].eventWaitNano = 0;
    processTable[index].blocked = false;
    processTable[index].requestedResource = 0;

    //Un-allocate the resources and give them back to OSS
    for (int j = 0; j < 5; j++)
        RESOURCES[j] += processTable[index].resourcesAllocated[j];

    for (int& i : processTable[index].resourcesAllocated)
        i = 0;

    printResources();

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
    len = snprintf(buffer, sizeof(buffer), "OSS: Generating process %d and placing it in ready queue at time %d:%d\n",
                   userpid, seconds, nanoseconds);
    len += snprintf(buffer + len, sizeof(buffer) - len, "OSS: OSS spent %dns launching a new process\n",
                    CLOCKINCREMENT);
    len += snprintf(buffer + len, sizeof(buffer) - len, "OSS: Next launch time is %d:%d\n",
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
void blockProcess(int id, int s, int n, int r) {
    //Find the index of the PID entry in the process table
    int index = findProcessIndex(id);

    processTable[index].blocked = true;
    processTable[index].eventWaitSec = s;
    processTable[index].eventWaitNano = n;
    processTable[index].requestedResource = r;

    //Put blocked process into the blocked "queue"
    blocked[index] = id;
}


/*
 *  Function to go through process table and and unblock processes that need to be unblocked
 *  1 ==> unblock | 0 ==> remain blocked
 */
int unblockProcess() {
    int flag = 0;

    //Check if any blocked process can be unblocked by seeing if the requested resource is available
    for (auto& i : processTable) {
        if (i.occupied && i.blocked) {
            if (RESOURCES[i.requestedResource - 1] != 0) {
                snprintf(buffer, sizeof(buffer), "\nOSS: User %d previously requested R%d and is now being granted it\n",
                         i.pid, i.requestedResource);
                printToFile(buffer);

                flag = 1;
                i.eventWaitSec = 0;
                i.eventWaitNano = 0;
                i.blocked = false;
                RESOURCES[i.requestedResource - 1]--;
                i.resourcesAllocated[i.requestedResource - 1]++;
                i.requestedResource = 0;

                //remove blocked process from the blocked "queue" and add to the ready queue
                int index = findProcessIndex(i.pid);
                blocked[index] = 0;
                readyQ.push_back(i.pid);

                recordGrant();
            }
        }
    }

    return flag;
}


/*
 * Function to print the available resources and the allocated resources
 */

void printResources() {
    int len = 0;
    static char multiBuffer[4600];

    // Print the resources available to user processes
    len = snprintf(multiBuffer, sizeof(multiBuffer),"\n---------- Total resources available ----------\n%7s", "");

    for (int i = 1; i <= 5; i++)
        len += snprintf(multiBuffer + len, sizeof(multiBuffer) - len,"%8s%d", "R", i);

    len += snprintf(multiBuffer + len, sizeof(multiBuffer) - len,"\n%8s", "");

    for (auto& i : RESOURCES)
        len += snprintf(multiBuffer + len, sizeof(multiBuffer) - len,"%8d%s", i, " ");

    len += snprintf(multiBuffer + len, sizeof(multiBuffer) - len, "\n");

    printToFile(multiBuffer);

    // Print the resources allocated to each user process
    len = snprintf(multiBuffer, sizeof(multiBuffer),"\n---------- Total resources allocated ----------\n%7s", "PID");

    for (int i = 1; i <= 5; i++)
        len += snprintf(multiBuffer + len, sizeof(multiBuffer) - len,"%8s%d", "R", i);

    len += snprintf(multiBuffer + len, sizeof(multiBuffer) - len, "\n");

    for (auto& i : processTable) {
        if (i.occupied) {
            len += snprintf(multiBuffer + len, sizeof(multiBuffer) - len,"%8d", i.pid);

            for (int j : i.resourcesAllocated)
                len += snprintf(multiBuffer + len, sizeof(multiBuffer) - len,"%8d%s", j, " ");

            len += snprintf(multiBuffer + len, sizeof(multiBuffer) - len, "\n");
        }
    }

    printToFile(multiBuffer);
}



/*
 * Function to run the deadlock detection algorithm
 */
void deadlockDetectionAlgorithm(int s, int n) {
    snprintf(buffer, sizeof(buffer), "\nOSS: Running deadlock detection at time %d:%d\n", s, n);
    printToFile(buffer);

    deadlockChecks++;

    //Create temporary copies of the resource and process tables
    int tempResources[5];
    PCB tempTable[20];
    bool finished[20] = {false};
    bool progress;
    int deadLockedProcesses[20] = {};
    int len;

    for (int i = 0; i < 5; i++) {
        tempResources[i] = RESOURCES[i];
    }

    for (int i = 0; i < 20; i++) {
        tempTable[i] = processTable[i];
    }

    /*
     * Simulate process completion by checking whether each process can obtain its requested resource. If so,
     * release its allocated resources into the temporary Available vector.
     */
    do {
        progress = false;

        for (int i = 0; i < 20; i++) {
            //Skip empty PCB slots and completed processes
            if (!tempTable[i].occupied || finished[i])
                continue;

            //If blocked, check whether its request can be satisfied
            if (tempTable[i].blocked) {
                int resource = tempTable[i].requestedResource - 1;

                if (resource < 0 || resource >= 5)
                    continue;

                if (tempResources[resource] == 0)
                    continue;
            }

            //Process can finish, releasing its allocated resources
            for (int j = 0; j < 5; j++) {
                tempResources[j] += tempTable[i].resourcesAllocated[j];
            }

            finished[i] = true;
            progress = true;
        }
    }
    while (progress);


    //Get the list of deadlocked processes
    for (int i = 0; i < 20; i++) {
        if (!tempTable[i].occupied || finished[i])
            continue;

        deadLockedProcesses[i] = tempTable[i].pid;
    }


    /*
     * Any remaining unfinished processes are deadlocked. Terminate one victim, attempt to unblock waiting processes,
     * and recursively check the updated system for another deadlock.
     */
    for (int i = 0; i < 20; i++) {
        if (!tempTable[i].occupied || finished[i])
            continue;

        //The process cannot finish in the simulated state
        len = snprintf(buffer, sizeof(buffer), "OSS: Processes ");
        for (auto j : deadLockedProcesses) {
            if (j > 0)
                len += snprintf(buffer + len, sizeof(buffer) - len, "%d, ", j);
        }
        len += snprintf(buffer + len, sizeof(buffer) - len, "are deadlocked\n");
        len += snprintf(buffer + len, sizeof(buffer) - len, "OSS: Attempting to resolve deadlock...\n");
        printToFile(buffer);
        handleDeadlock(selectVictim(deadLockedProcesses, s, n));

        //Try granting newly available resources
        unblockProcess();

        //Reevaluate the updated system
        deadlockDetectionAlgorithm(s, n);

        return;
    }

    fprintf(outputFile,"OSS: No deadlock detected\n");
}


/*
 * Function that selects a victim process to terminate by least time spent in the system
 */
int selectVictim(int arr[], int s, int n) {
    // printTable(s, n);

    struct smallPCB {
        pid_t pid;
        int startSeconds;
        int startNano;
    };

    //Fill in a smaller temporary table with deadlocked processes
    smallPCB tempTable[20];
    int count = 0;

    for (int i = 0; i < 20; i++) {
        if (arr[i] == 0)
            continue;

        int index = findProcessIndex(arr[i]);

        tempTable[count].pid = arr[i];
        tempTable[count].startSeconds = processTable[index].startSeconds;
        tempTable[count].startNano = processTable[index].startNano;

        count++;
    }

    //Initially assume the first process is the victim
    smallPCB victimProcess = tempTable[0];

    //Find the youngest deadlocked process
    for (int i = 1; i < count; i++) {
        if (tempTable[i].startSeconds > victimProcess.startSeconds ||
            (tempTable[i].startSeconds == victimProcess.startSeconds &&
             tempTable[i].startNano > victimProcess.startNano)) {

            victimProcess.pid = tempTable[i].pid;
            victimProcess.startSeconds = tempTable[i].startSeconds;
            victimProcess.startNano = tempTable[i].startNano;
             }
    }

    return victimProcess.pid;
}


/*
 * Function to handle a deadlock
 */
void handleDeadlock(int id) {
    deadlockKills++;

    //Tell process to terminate
    sndbuf.mtype = id;
    sndbuf.intData = -1;

    snprintf(buffer, sizeof(buffer), "OSS: Terminating the youngest process %d\n", id);
    printToFile(buffer);

    if (msgsnd(msqid, &sndbuf, sizeof(msgbuffer) - sizeof(long), 0) == -1) {
        printf("OSS failed to send message to user %d!\n", id);
        handler(SIGTERM);
    }

    //Wait for the user to acknowledge termination
    if (msgrcv(msqid, &rcvbuf, sizeof(msgbuffer) - sizeof(long), getpid(), 0) == -1) {
        printf("OSS failed to receive termination acknowledgment\n");
        handler(SIGTERM);
    }

    //Verify the termination acknowledgment
    if (rcvbuf.intData != 0) {
        fprintf(stderr, "OSS: Unexpected termination acknowledgment: %d\n", rcvbuf.intData);
        handler(SIGTERM);
    }

    //Reap the terminated child
    if (waitpid(id, nullptr, 0) == -1) {
        perror("OSS failed to reap terminated child");
        handler(SIGTERM);
    }

    //remove blocked process from the blocked "queue"
    int index = findProcessIndex(id);
    blocked[index] = 0;

    deleteEntry(id);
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
 * Helper function for printing every 20 requests or every request if verbose is on
 */
void recordGrant() {
    grantedRequests++;

    if (verbose || grantedRequests % 20 == 0)
        printResources();
}