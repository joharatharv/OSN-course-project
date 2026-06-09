#include "common.h"

// Client state
typedef struct {
    int nm_socket;
    char username[MAX_USERNAME_LEN];
    char client_ip[16];
    char nm_ip[16];       // Name Server IP address
    int client_port;
    int running;
    int is_connected;
} client_t;

static client_t client;

// Function prototypes
int init_client(const char* nm_ip);
int connect_to_nm();
void disconnect_from_nm();
void print_help();
void process_command(const char* input);
void handle_view_command(const char* flags);
void handle_read_command(const char* filename);
void handle_create_command(const char* filename);
void handle_write_command(const char* filename);
void handle_delete_command(const char* filename);
void handle_info_command(const char* filename);
void handle_stream_command(const char* filename);
void handle_exec_command(const char* filename);
void handle_list_command();
void handle_addaccess_command(const char* args);
void handle_remaccess_command(const char* args);
void handle_undo_command(const char* filename);
// BONUS: Access Requests
void handle_request_access_command(const char* filename);
void handle_view_requests_command();
void handle_approve_request_command(const char* args);
void handle_reject_request_command(const char* args);
int send_request_to_nm(network_message_t* msg, network_message_t* response);
int connect_to_storage_server(const char* ss_info);
void print_error(error_code_t error_code, const char* message);
void cleanup_client();

// External logging functions
extern int init_logging();
extern void close_logging();
extern void log_operation(const char* component, const char* level, const char* client_ip, 
                         int client_port, const char* username, const char* operation, 
                         const char* filename, const char* result);

int main(int argc, char* argv[]) {
    char* nm_ip = "127.0.0.1";  // Default to localhost
    
    // Parse command line arguments
    // Usage: ./client [nm_ip]
    if (argc >= 2) {
        nm_ip = argv[1];  // Name Server IP address
    }
    
    printf("=== LangOS Distributed Document Collaboration System ===\n");
    printf("Welcome to the Client Interface!\n");
    printf("Connecting to Name Server at %s:%d...\n\n", nm_ip, NM_PORT);
    
    // Initialize logging
    if (init_logging() < 0) {
        fprintf(stderr, "Failed to initialize logging\n");
        return -1;
    }
    
    // Initialize client
    if (init_client(nm_ip) < 0) {
        fprintf(stderr, "Failed to initialize client\n");
        close_logging();
        return -1;
    }
    
    // Connect to Name Server
    if (connect_to_nm() < 0) {
        fprintf(stderr, "Failed to connect to Name Server\n");
        cleanup_client();
        close_logging();
        return -1;
    }
    
    printf("Connected to Name Server successfully!\n");
    printf("Type 'help' for available commands or 'quit' to exit.\n\n");
    
    // Main command loop
    char input[1024];
    while (client.running) {
        printf("%s@LangOS:~$ ", client.username);
        fflush(stdout);
        
        if (!fgets(input, sizeof(input), stdin)) {
            break;
        }
        
        // Remove trailing newline
        input[strcspn(input, "\n")] = '\0';
        
        if (strlen(input) == 0) {
            continue;
        }
        
        if (strcmp(input, "quit") == 0 || strcmp(input, "exit") == 0) {
            break;
        }
        
        if (strcmp(input, "help") == 0) {
            print_help();
            continue;
        }
        
        process_command(input);
    }
    
    cleanup_client();
    close_logging();
    printf("Goodbye!\n");
    
    return 0;
}

int init_client(const char* nm_ip) {
    memset(&client, 0, sizeof(client));
    
    // Get username from user
    printf("Enter your username: ");
    fflush(stdout);
    if (!fgets(client.username, sizeof(client.username), stdin)) {
        return -1;
    }
    
    // Remove trailing newline
    client.username[strcspn(client.username, "\n")] = '\0';
    
    // Validate username
    if (validate_username(client.username) != SUCCESS) {
        printf("Invalid username. Please use only alphanumeric characters, underscore, and dash.\n");
        return -1;
    }
    
    strcpy(client.client_ip, "127.0.0.1");
    strcpy(client.nm_ip, nm_ip);  // Store Name Server IP
    client.client_port = DEFAULT_CLIENT_PORT;
    client.running = 1;
    client.is_connected = 0;
    
    return 0;
}

int connect_to_nm() {
    client.nm_socket = connect_to_server(client.nm_ip, NM_PORT);
    if (client.nm_socket < 0) {
        return -1;
    }
    
    // Send registration message
    network_message_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.type = MSG_REGISTER_CLIENT;
    strcpy(msg.username, client.username);
    snprintf(msg.data, sizeof(msg.data), "%d", client.client_port);
    
    send_message(client.nm_socket, &msg);
    
    // Wait for response
    network_message_t response;
    if (receive_message(client.nm_socket, &response) < 0) {
        close(client.nm_socket);
        return -1;
    }
    
    if (response.type == MSG_ERROR) {
        print_error(response.error_code, response.data);
        close(client.nm_socket);
        return -1;
    }
    
    client.is_connected = 1;
    log_operation("CLIENT", "INFO", client.client_ip, client.client_port, 
                 client.username, "CONNECT", NULL, "Connected to Name Server");
    
    return 0;
}

void disconnect_from_nm() {
    if (client.is_connected && client.nm_socket >= 0) {
        close(client.nm_socket);
        client.is_connected = 0;
    }
}

void print_help() {
    printf("\n=== Available Commands ===\n");
    printf("VIEW [flags]           - List files (flags: -a for all, -l for details)\n");
    printf("READ <filename>        - Read file content\n");
    printf("CREATE <filename>      - Create a new file\n");
    printf("WRITE <filename> <sentence_num> - Write to file (interactive mode)\n");
    printf("DELETE <filename>      - Delete a file (owner only)\n");
    printf("INFO <filename>        - Get file information\n");
    printf("STREAM <filename>      - Stream file content word by word\n");
    printf("EXEC <filename>        - Execute file as shell commands\n");
    printf("LIST                   - List all users in the system\n");
    printf("ADDACCESS -R <filename> <username> - Add read access\n");
    printf("ADDACCESS -W <filename> <username> - Add write access\n");
    printf("REMACCESS <filename> <username>    - Remove access\n");
    printf("UNDO <filename>        - Undo last change to file\n");
    printf("\n=== BONUS: Access Requests ===\n");
    printf("REQUEST <filename>     - Request access to a file\n");
    printf("VIEWREQUESTS          - View pending access requests (owner)\n");
    printf("APPROVE <filename> <username> - Approve access request\n");
    printf("REJECT <filename> <username>  - Reject access request\n");
    printf("\n=== General ===\n");
    printf("help                   - Show this help\n");
    printf("quit/exit              - Exit the client\n");
    printf("========================\n\n");
}

void process_command(const char* input) {
    char command[64];
    char args[960];
    
    // Parse command and arguments
    int parsed = sscanf(input, "%63s %959[^\n]", command, args);
    if (parsed < 1) {
        printf("Invalid command\n");
        return;
    }
    
    // Convert command to uppercase
    for (int i = 0; command[i]; i++) {
        command[i] = toupper(command[i]);
    }
    
    if (strcmp(command, "VIEW") == 0) {
        handle_view_command(parsed > 1 ? args : "");
    } else if (strcmp(command, "READ") == 0) {
        if (parsed < 2) {
            printf("Usage: READ <filename>\n");
            return;
        }
        handle_read_command(args);
    } else if (strcmp(command, "CREATE") == 0) {
        if (parsed < 2) {
            printf("Usage: CREATE <filename>\n");
            return;
        }
        handle_create_command(args);
    } else if (strcmp(command, "WRITE") == 0) {
        if (parsed < 2) {
            printf("Usage: WRITE <filename> <sentence_number>\n");
            return;
        }
        handle_write_command(args);
    } else if (strcmp(command, "DELETE") == 0) {
        if (parsed < 2) {
            printf("Usage: DELETE <filename>\n");
            return;
        }
        handle_delete_command(args);
    } else if (strcmp(command, "INFO") == 0) {
        if (parsed < 2) {
            printf("Usage: INFO <filename>\n");
            return;
        }
        handle_info_command(args);
    } else if (strcmp(command, "STREAM") == 0) {
        if (parsed < 2) {
            printf("Usage: STREAM <filename>\n");
            return;
        }
        handle_stream_command(args);
    } else if (strcmp(command, "EXEC") == 0) {
        if (parsed < 2) {
            printf("Usage: EXEC <filename>\n");
            return;
        }
        handle_exec_command(args);
    } else if (strcmp(command, "LIST") == 0) {
        handle_list_command();
    } else if (strcmp(command, "ADDACCESS") == 0) {
        if (parsed < 2) {
            printf("Usage: ADDACCESS -R/-W <filename> <username>\n");
            return;
        }
        handle_addaccess_command(args);
    } else if (strcmp(command, "REMACCESS") == 0) {
        if (parsed < 2) {
            printf("Usage: REMACCESS <filename> <username>\n");
            return;
        }
        handle_remaccess_command(args);
    } else if (strcmp(command, "UNDO") == 0) {
        if (parsed < 2) {
            printf("Usage: UNDO <filename>\n");
            return;
        }
        handle_undo_command(args);
    } else if (strcmp(command, "REQUEST") == 0) {
        if (parsed < 2) {
            printf("Usage: REQUEST <filename>\n");
            return;
        }
        handle_request_access_command(args);
    } else if (strcmp(command, "VIEWREQUESTS") == 0) {
        handle_view_requests_command();
    } else if (strcmp(command, "APPROVE") == 0) {
        if (parsed < 2) {
            printf("Usage: APPROVE <filename> <username>\n");
            return;
        }
        handle_approve_request_command(args);
    } else if (strcmp(command, "REJECT") == 0) {
        if (parsed < 2) {
            printf("Usage: REJECT <filename> <username>\n");
            return;
        }
        handle_reject_request_command(args);
    } else {
        printf("Unknown command: %s\n", command);
        printf("Type 'help' for available commands.\n");
    }
}

void handle_view_command(const char* flags) {
    network_message_t msg, response;
    memset(&msg, 0, sizeof(msg));
    
    msg.type = MSG_VIEW_FILES;
    strcpy(msg.username, client.username);
    strcpy(msg.flags, flags);
    
    if (send_request_to_nm(&msg, &response) == 0) {
        if (response.type == MSG_RESPONSE) {
            // Check flags to determine format
            int show_details = (strstr(flags, "l") != NULL);
            
            if (show_details) {
                // Format as table with details
                printf("\n---------------------------------------------------------\n");
                printf("|  Filename  | Words | Chars | Last Access Time | Owner |\n");
                printf("|------------|-------|-------|------------------|-------|\n");
                
                if (strlen(response.data) > 0) {
                    // Parse each line from the response
                    char* line_start = response.data;
                    char* line_end;
                    
                    while ((line_end = strchr(line_start, '\n')) != NULL) {
                        *line_end = '\0'; // Temporarily null-terminate the line
                        
                        // Parse the line format: "filename | Owner: owner | Words: count | Chars: count | Modified: timestamp"
                        char filename[MAX_FILENAME_LEN];
                        char owner[MAX_USERNAME_LEN];
                        int word_count = 0, char_count = 0;
                        char timestamp[64];
                        
                        // Extract filename (everything before first |)
                        char* pipe_pos = strchr(line_start, '|');
                        if (pipe_pos) {
                            strncpy(filename, line_start, pipe_pos - line_start);
                            filename[pipe_pos - line_start] = '\0';
                            
                            // Trim whitespace from filename
                            char* end = filename + strlen(filename) - 1;
                            while (end > filename && (*end == ' ' || *end == '\t')) *end-- = '\0';
                            
                            // Parse the rest of the line
                            if (sscanf(pipe_pos, "| Owner: %63s | Words: %d | Chars: %d | Modified: %63[^\n]", 
                                      owner, &word_count, &char_count, timestamp) >= 4) {
                                
                                // Format timestamp to remove newline and make it shorter
                                char* newline = strchr(timestamp, '\n');
                                if (newline) *newline = '\0';
                                
                                // Truncate timestamp for better table formatting
                                char short_timestamp[20];
                                if (strlen(timestamp) > 19) {
                                    strncpy(short_timestamp, timestamp, 16);
                                    short_timestamp[16] = '\0';
                                    strcat(short_timestamp, "...");
                                } else {
                                    strcpy(short_timestamp, timestamp);
                                }
                                
                                // Print formatted table row
                                printf("| %-10.10s | %5d | %5d | %-16.16s | %-5.5s |\n", 
                                       filename, word_count, char_count, short_timestamp, owner);
                            }
                        }
                        
                        line_start = line_end + 1; // Move to next line
                    }
                } else {
                    printf("|            |       |       |                  |       |\n");
                    printf("| No files found                                        |\n");
                }
                printf("---------------------------------------------------------\n");
            } else {
                // Simple list format
                printf("\n=== Files ===\n");
                if (strlen(response.data) > 0) {
                    printf("%s", response.data);
                } else {
                    printf("No files found.\n");
                }
                printf("=============\n");
            }
        } else {
            print_error(response.error_code, response.data);
        }
    }
}

void handle_read_command(const char* filename) {
    // First get storage server info from NM
    network_message_t msg, response;
    memset(&msg, 0, sizeof(msg));
    
    msg.type = MSG_READ_FILE;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);
    
    if (send_request_to_nm(&msg, &response) == 0) {
        if (response.type == MSG_RESPONSE) {
            // Connect to storage server
            int ss_socket = connect_to_storage_server(response.data);
            if (ss_socket >= 0) {
                // Send read request to storage server
                send_message(ss_socket, &msg);
                
                // Receive file content
                network_message_t ss_response;
                if (receive_message(ss_socket, &ss_response) == 0) {
                    if (ss_response.type == MSG_RESPONSE) {
                        printf("\n=== File Content: %s ===\n", filename);
                        printf("%s\n", ss_response.data);
                        printf("========================\n");
                    } else {
                        print_error(ss_response.error_code, ss_response.data);
                    }
                }
                
                close(ss_socket);
            }
        } else {
            print_error(response.error_code, response.data);
        }
    }
}

void handle_create_command(const char* filename) {
    network_message_t msg, response;
    memset(&msg, 0, sizeof(msg));
    
    msg.type = MSG_CREATE_FILE;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);
    
    if (send_request_to_nm(&msg, &response) == 0) {
        if (response.type == MSG_RESPONSE) {
            printf("File '%s' created successfully.\n", filename);
        } else {
            print_error(response.error_code, response.data);
        }
    }
}

void handle_write_command(const char* args) {
    char filename[MAX_FILENAME_LEN];
    int sentence_num;
    
    if (sscanf(args, "%255s %d", filename, &sentence_num) != 2) {
        printf("Usage: WRITE <filename> <sentence_number>\n");
        return;
    }
    
    // First get storage server info from NM
    network_message_t msg, response;
    memset(&msg, 0, sizeof(msg));
    
    msg.type = MSG_WRITE_FILE;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);
    msg.sentence_num = sentence_num;
    
    if (send_request_to_nm(&msg, &response) == 0) {
        if (response.type == MSG_RESPONSE) {
            // Connect to storage server and validate sentence index BEFORE starting interactive mode
            int ss_socket = connect_to_storage_server(response.data);
            if (ss_socket >= 0) {
                // Send a dummy write request with word_index = -1 to validate sentence index only
                network_message_t validation_msg;
                memset(&validation_msg, 0, sizeof(validation_msg));
                validation_msg.type = MSG_WRITE_FILE;
                strcpy(validation_msg.username, client.username);
                strcpy(validation_msg.filename, filename);
                validation_msg.sentence_num = sentence_num;
                validation_msg.word_index = -1; // Special flag for validation only
                strcpy(validation_msg.data, ""); // Empty content for validation
                
                send_message(ss_socket, &validation_msg);
                
                // Check validation response
                network_message_t validation_response;
                if (receive_message(ss_socket, &validation_response) == 0) {
                    if (validation_response.type == MSG_ERROR) {
                        // Sentence validation failed - show error and exit
                        print_error(validation_response.error_code, validation_response.data);
                        close(ss_socket);
                        return;
                    }
                }
                
                // Validation passed - proceed with interactive write mode
                printf("Write mode activated for sentence %d in file '%s'\n", sentence_num, filename);
                printf("Enter word updates in format: <word_index> <content>\n");
                printf("Type 'ETIRW' to finish and release the sentence lock.\n");
                
                char input[512];
                while (1) {
                    printf("WRITE> ");
                    fflush(stdout);
                    
                    if (!fgets(input, sizeof(input), stdin)) {
                        break;
                    }
                    
                    input[strcspn(input, "\n")] = '\0';
                    
                    if (strcmp(input, "ETIRW") == 0) {
                        printf("Write session completed.\n");
                        break;
                    }
                    
                    int word_index;
                    char content[MAX_BUFFER_SIZE];
                    
                    // Parse word index and remaining content
                    if (sscanf(input, "%d", &word_index) == 1) {
                        // Find the start of content after the word index
                        char* content_start = input;
                        
                        // Skip the word index number
                        while (*content_start && !isspace(*content_start)) {
                            content_start++;
                        }
                        
                        // Skip whitespace after the word index
                        while (*content_start && isspace(*content_start)) {
                            content_start++;
                        }
                        
                        // Copy the remaining content
                        if (*content_start) {
                            strncpy(content, content_start, sizeof(content) - 1);
                            content[sizeof(content) - 1] = '\0';
                            
                            // Send write operation to storage server
                            network_message_t write_msg;
                            memset(&write_msg, 0, sizeof(write_msg));
                            write_msg.type = MSG_WRITE_FILE;
                            strcpy(write_msg.username, client.username);
                            strcpy(write_msg.filename, filename);
                            write_msg.sentence_num = sentence_num;
                            write_msg.word_index = word_index;
                            strcpy(write_msg.data, content);
                            
                            send_message(ss_socket, &write_msg);
                            
                            // Receive acknowledgment
                            network_message_t ack;
                            if (receive_message(ss_socket, &ack) == 0) {
                                if (ack.type == MSG_RESPONSE) {
                                    printf("Word %d updated successfully.\n", word_index);
                                } else {
                                    print_error(ack.error_code, ack.data);
                                }
                            }
                        } else {
                            printf("No content provided after word index.\n");
                        }
                    } else {
                        printf("Invalid format. Use: <word_index> <content>\n");
                    }
                }
                
                close(ss_socket);
            }
        } else {
            print_error(response.error_code, response.data);
        }
    }
}

void handle_stream_command(const char* filename) {
    // First get storage server info from NM
    network_message_t msg, response;
    memset(&msg, 0, sizeof(msg));
    
    msg.type = MSG_STREAM_FILE;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);
    
    if (send_request_to_nm(&msg, &response) == 0) {
        if (response.type == MSG_RESPONSE) {
            int ss_socket = connect_to_storage_server(response.data);
            if (ss_socket >= 0) {
                // Send stream request
                send_message(ss_socket, &msg);
                
                printf("\n=== Streaming: %s ===\n", filename);
                
                // Receive and display words
                network_message_t word_msg;
                while (receive_message(ss_socket, &word_msg) == 0) {
                    if (word_msg.type == MSG_RESPONSE) {
                        if (strcmp(word_msg.data, "STOP") == 0) {
                            break;
                        }
                        printf("%s ", word_msg.data);
                        fflush(stdout);
                    } else {
                        print_error(word_msg.error_code, word_msg.data);
                        break;
                    }
                }
                
                printf("\n=== Stream Complete ===\n");
                close(ss_socket);
            }
        } else {
            print_error(response.error_code, response.data);
        }
    }
}

int send_request_to_nm(network_message_t* msg, network_message_t* response) {
    if (!client.is_connected) {
        printf("Not connected to Name Server\n");
        return -1;
    }
    
    // Use the existing persistent connection
    send_message(client.nm_socket, msg);
    
    if (receive_message(client.nm_socket, response) < 0) {
        printf("Failed to receive response from Name Server\n");
        // Try to reconnect once if communication failed
        disconnect_from_nm();
        if (connect_to_nm() >= 0) {
            send_message(client.nm_socket, msg);
            if (receive_message(client.nm_socket, response) >= 0) {
                return 0;
            }
        }
        return -1;
    }
    
    return 0;
}

int connect_to_storage_server(const char* ss_info) {
    char ip[16];
    int port;
    
    if (sscanf(ss_info, "%15[^:]:%d", ip, &port) != 2) {
        printf("Invalid storage server info: %s\n", ss_info);
        return -1;
    }
    
    return connect_to_server(ip, port);
}

void print_error(error_code_t error_code, const char* message) {
    printf("Error (%d): %s\n", error_code, message);
}

void cleanup_client() {
    client.running = 0;
    
    if (client.is_connected && client.nm_socket >= 0) {
        // Send disconnect message
        network_message_t msg;
        memset(&msg, 0, sizeof(msg));
        msg.type = MSG_DISCONNECT;
        strcpy(msg.username, client.username);
        
        send_message(client.nm_socket, &msg);
        close(client.nm_socket);
    }
    
    log_operation("CLIENT", "INFO", client.client_ip, client.client_port, 
                 client.username, "DISCONNECT", NULL, "Client disconnected");
}

// Additional handler implementations for remaining commands...
void handle_delete_command(const char* filename) {
    network_message_t msg, response;
    memset(&msg, 0, sizeof(msg));
    
    msg.type = MSG_DELETE_FILE;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);
    
    if (send_request_to_nm(&msg, &response) == 0) {
        if (response.type == MSG_RESPONSE) {
            printf("File '%s' deleted successfully.\n", filename);
        } else {
            print_error(response.error_code, response.data);
        }
    }
}

void handle_info_command(const char* filename) {
    network_message_t msg, response;
    memset(&msg, 0, sizeof(msg));
    
    msg.type = MSG_INFO_FILE;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);
    
    if (send_request_to_nm(&msg, &response) == 0) {
        if (response.type == MSG_RESPONSE) {
            // Parse the response data and format it with arrows
            char* data = response.data;
            char line[512];
            
            printf("Client: INFO %s\n", filename);
            
            // Split response into lines and add arrow prefixes
            char* line_start = data;
            char* line_end;
            
            while ((line_end = strchr(line_start, '\n')) != NULL) {
                *line_end = '\0'; // Temporarily null-terminate the line
                
                // Add arrow prefix and print the line
                printf("--> %s\n", line_start);
                
                line_start = line_end + 1; // Move to next line
            }
            
            // Handle any remaining content without newline
            if (strlen(line_start) > 0) {
                printf("--> %s\n", line_start);
            }
        } else {
            print_error(response.error_code, response.data);
        }
    }
}

void handle_list_command() {
    network_message_t msg, response;
    memset(&msg, 0, sizeof(msg));
    
    msg.type = MSG_LIST_USERS;
    strcpy(msg.username, client.username);
    
    if (send_request_to_nm(&msg, &response) == 0) {
        if (response.type == MSG_RESPONSE) {
            // printf("Client: LIST\n");
            
            // Parse the response data (usernames separated by newlines)
            char* data = response.data;
            char* line_start = data;
            char* line_end;
            
            while ((line_end = strchr(line_start, '\n')) != NULL) {
                *line_end = '\0'; // Temporarily null-terminate the line
                
                // Only print non-empty usernames
                if (strlen(line_start) > 0) {
                    printf("--> %s\n", line_start);
                }
                
                line_start = line_end + 1; // Move to next line
            }
            
            // Handle any remaining content without newline
            if (strlen(line_start) > 0) {
                printf("--> %s\n", line_start);
            }
        } else {
            print_error(response.error_code, response.data);
        }
    }
}

void handle_exec_command(const char* filename) {
    network_message_t msg, response;
    memset(&msg, 0, sizeof(msg));
    
    msg.type = MSG_EXEC_FILE;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);
    
    if (send_request_to_nm(&msg, &response) == 0) {
        if (response.type == MSG_RESPONSE) {
            printf("\n=== Execution Output ===\n");
            printf("%s", response.data);
            printf("========================\n");
        } else {
            print_error(response.error_code, response.data);
        }
    }
}

void handle_addaccess_command(const char* args) {
    char flag[8], filename[MAX_FILENAME_LEN], username[MAX_USERNAME_LEN];
    
    if (sscanf(args, "%7s %255s %63s", flag, filename, username) != 3) {
        printf("Usage: ADDACCESS -R/-W <filename> <username>\n");
        return;
    }
    
    network_message_t msg, response;
    memset(&msg, 0, sizeof(msg));
    
    msg.type = MSG_ADD_ACCESS;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);
    strcpy(msg.data, username);
    
    if (strcmp(flag, "-R") == 0) {
        msg.access_type = ACCESS_READ;
    } else if (strcmp(flag, "-W") == 0) {
        msg.access_type = ACCESS_READ_WRITE;
    } else {
        printf("Invalid flag. Use -R for read access or -W for write access.\n");
        return;
    }
    
    if (send_request_to_nm(&msg, &response) == 0) {
        if (response.type == MSG_RESPONSE) {
            printf("Access granted successfully.\n");
        } else {
            print_error(response.error_code, response.data);
        }
    }
}

void handle_remaccess_command(const char* args) {
    char filename[MAX_FILENAME_LEN], username[MAX_USERNAME_LEN];
    
    if (sscanf(args, "%255s %63s", filename, username) != 2) {
        printf("Usage: REMACCESS <filename> <username>\n");
        return;
    }
    
    network_message_t msg, response;
    memset(&msg, 0, sizeof(msg));
    
    msg.type = MSG_REM_ACCESS;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);
    strcpy(msg.data, username);
    
    if (send_request_to_nm(&msg, &response) == 0) {
        if (response.type == MSG_RESPONSE) {
            printf("Access removed successfully.\n");
        } else {
            print_error(response.error_code, response.data);
        }
    }
}

void handle_undo_command(const char* filename) {
    // First get storage server info from NM
    network_message_t msg, response;
    memset(&msg, 0, sizeof(msg));
    
    msg.type = MSG_UNDO;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);
    
    if (send_request_to_nm(&msg, &response) == 0) {
        if (response.type == MSG_RESPONSE) {
            int ss_socket = connect_to_storage_server(response.data);
            if (ss_socket >= 0) {
                // Send undo request to storage server
                send_message(ss_socket, &msg);
                
                // Receive acknowledgment
                network_message_t ss_response;
                if (receive_message(ss_socket, &ss_response) == 0) {
                    if (ss_response.type == MSG_RESPONSE) {
                        printf("Undo operation completed successfully.\n");
                    } else {
                        print_error(ss_response.error_code, ss_response.data);
                    }
                }
                
                close(ss_socket);
            }
        } else {
            print_error(response.error_code, response.data);
        }
    }
}

// ========== BONUS FEATURE: ACCESS REQUESTS ==========

void handle_request_access_command(const char* filename) {
    network_message_t msg, response;
    memset(&msg, 0, sizeof(msg));
    
    msg.type = MSG_REQUEST_ACCESS;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);
    msg.access_type = ACCESS_READ;  // Default to read access
    
    if (send_request_to_nm(&msg, &response) == 0) {
        if (response.type == MSG_RESPONSE) {
            printf("Access request sent to file owner.\n");
        } else {
            print_error(response.error_code, response.data);
        }
    }
}

void handle_view_requests_command() {
    network_message_t msg, response;
    memset(&msg, 0, sizeof(msg));
    
    msg.type = MSG_VIEW_REQUESTS;
    strcpy(msg.username, client.username);
    
    if (send_request_to_nm(&msg, &response) == 0) {
        if (response.type == MSG_RESPONSE) {
            printf("\n=== Pending Access Requests ===\n");
            if (strlen(response.data) > 0) {
                printf("%s", response.data);
            } else {
                printf("No pending requests.\n");
            }
            printf("================================\n");
        } else {
            print_error(response.error_code, response.data);
        }
    }
}

void handle_approve_request_command(const char* args) {
    char filename[MAX_FILENAME_LEN], username[MAX_USERNAME_LEN];
    
    if (sscanf(args, "%255s %63s", filename, username) != 2) {
        printf("Usage: APPROVE <filename> <username>\n");
        return;
    }
    
    network_message_t msg, response;
    memset(&msg, 0, sizeof(msg));
    
    msg.type = MSG_APPROVE_REQUEST;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);
    strcpy(msg.data, username);  // Requester username
    
    if (send_request_to_nm(&msg, &response) == 0) {
        if (response.type == MSG_RESPONSE) {
            printf("Access request approved. User '%s' now has read access to '%s'.\n", 
                   username, filename);
        } else {
            print_error(response.error_code, response.data);
        }
    }
}

void handle_reject_request_command(const char* args) {
    char filename[MAX_FILENAME_LEN], username[MAX_USERNAME_LEN];
    
    if (sscanf(args, "%255s %63s", filename, username) != 2) {
        printf("Usage: REJECT <filename> <username>\n");
        return;
    }
    
    network_message_t msg, response;
    memset(&msg, 0, sizeof(msg));
    
    msg.type = MSG_REJECT_REQUEST;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);
    strcpy(msg.data, username);  // Requester username
    
    if (send_request_to_nm(&msg, &response) == 0) {
        if (response.type == MSG_RESPONSE) {
            printf("Access request rejected for user '%s'.\n", username);
        } else {
            print_error(response.error_code, response.data);
        }
    }
}