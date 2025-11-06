#include "userapp.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
// Additional headers as needed


// Register process with kernel module
void register_process(unsigned int pid)
{
    // open the proc file and printing errors if we cant
    FILE *f = fopen("/proc/kmlab/status", "w");
    if (!f) {
        perror("open /proc/kmlab/status");
        exit(1);

    }
    fprintf(f, "%u\n", pid); // write pid and newline to procfile
    fclose(f); // close da file
     // Insert your code here ...
   
}

int main(int argc, char* argv[])
{
    int __expire = 10;
    time_t start_time = time(NULL);

    if (argc == 2) {
        __expire = atoi(argv[1]);
    }

    register_process(getpid());



    // Terminate user application if the time has expired
    while (1) {
        if ((int)(time(NULL) - start_time) > __expire) {
            break;
        }
    }

	return 0;
}
