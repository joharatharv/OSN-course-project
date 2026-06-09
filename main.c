#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void print_usage(const char* program_name) {
    printf("LangOS Distributed Document Collaboration System\n");
    printf("Usage: %s <component> [args...]\n\n", program_name);
    printf("Components:\n");
    printf("  nm                     - Start Name Server\n");
    printf("  ss [nm_port] [client_port] - Start Storage Server (default ports: 8081 8082)\n");
    printf("  client                 - Start Client\n");
    printf("\nExamples:\n");
    printf("  %s nm                  # Start Name Server on default port 8080\n", program_name);
    printf("  %s ss                  # Start Storage Server with default ports\n", program_name);
    printf("  %s ss 8091 8092        # Start Storage Server with custom ports\n", program_name);
    printf("  %s client              # Start Client\n", program_name);
    printf("\nStartup Order:\n");
    printf("1. First start the Name Server: %s nm\n", program_name);
    printf("2. Then start one or more Storage Servers: %s ss\n", program_name);
    printf("3. Finally start Clients: %s client\n", program_name);
}

int main(int argc, char* argv[]) {
    if (argc < 2) {
        print_usage(argv[0]);
        return 1;
    }
    
    char* component = argv[1];
    
    if (strcmp(component, "nm") == 0) {
        // Start Name Server
        printf("Starting Name Server...\n");
        execl("bin/name_server", "name_server", NULL);
        perror("Failed to start Name Server");
        return 1;
    } else if (strcmp(component, "ss") == 0) {
        // Start Storage Server
        printf("Starting Storage Server...\n");
        if (argc == 2) {
            execl("bin/storage_server", "storage_server", NULL);
        } else if (argc == 4) {
            execl("bin/storage_server", "storage_server", argv[2], argv[3], NULL);
        } else {
            printf("Usage: %s ss [nm_port] [client_port]\n", argv[0]);
            return 1;
        }
        perror("Failed to start Storage Server");
        return 1;
    } else if (strcmp(component, "client") == 0) {
        // Start Client
        printf("Starting Client...\n");
        execl("bin/client", "client", NULL);
        perror("Failed to start Client");
        return 1;
    } else {
        printf("Unknown component: %s\n", component);
        print_usage(argv[0]);
        return 1;
    }
    
    return 0;
}