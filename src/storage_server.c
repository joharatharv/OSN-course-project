#include "common.h"
#include <dirent.h> // Include for DT_REG

// External logging functions - declare early to avoid conflicts
extern int init_logging();
extern void close_logging();
extern void log_operation(const char* component, const char* level, const char* client_ip, 
                         int client_port, const char* username, const char* operation, 
                         const char* filename, const char* result);
extern void log_network_message(const char* component, const char* direction, 
                               network_message_t* msg, const char* peer_info);
extern void log_system_event(const char* component, const char* event_type, const char* details);

// Storage Server state (renamed to avoid conflict with common.h)
typedef struct {
    int nm_socket;        // Connection TO name server
    int nm_listen_socket; // Socket listening FOR name server connections
    int client_socket;    // Socket listening for client connections
    int nm_port;
    int client_port;
    char storage_path[MAX_PATH_LEN];
    char server_ip[16];
    char nm_ip[16];       // Name Server IP address
    int server_id;
    int running;
    pthread_mutex_t ss_mutex;
    write_operation_t undo_stack[1000];
    int undo_count;
} ss_state_t;

static ss_state_t ss_server;

// Signal handler for clean shutdown
void signal_handler(int sig) {
    (void)sig;
    printf("\nReceived shutdown signal. Cleaning up...\n");
    ss_server.running = 0;
    
    // Close all sockets to wake up blocking calls
    if (ss_server.nm_socket >= 0) {
        close(ss_server.nm_socket);
        ss_server.nm_socket = -1;
    }
    if (ss_server.nm_listen_socket >= 0) {
        close(ss_server.nm_listen_socket);
        ss_server.nm_listen_socket = -1;
    }
    if (ss_server.client_socket >= 0) {
        close(ss_server.client_socket);
        ss_server.client_socket = -1;
    }
    
    log_system_event("SS", "SHUTDOWN", "Storage Server shutting down");
}

// Function prototypes
int init_storage_server(const char* bind_ip, const char* nm_ip, int nm_port, int client_port);
void* handle_nm_connection(void* arg);
void* handle_nm_requests(void* arg);
void* handle_client_connections(void* arg);
void* handle_client_request(void* arg);
void process_nm_message(network_message_t* msg);
void process_client_message(int client_fd, network_message_t* msg);
void handle_create_file_ss(network_message_t* msg);
void handle_delete_file_ss(network_message_t* msg);
void handle_read_file_ss(int client_fd, network_message_t* msg);
void handle_write_file_ss(int client_fd, network_message_t* msg);
void handle_stream_file_ss(int client_fd, network_message_t* msg);
void handle_undo_ss(int client_fd, network_message_t* msg);
int register_with_nm();
void send_heartbeat();
void* heartbeat_sender(void* arg);
char* get_file_path(const char* filename);
int read_file_content(const char* filepath, char* buffer, size_t buffer_size);
int write_file_content(const char* filepath, const char* content);
int append_to_file(const char* filepath, const char* content);
void update_file_stats(const char* filename);
void send_metadata_update(const char* filename, const char* content);
void discover_existing_files();
void cleanup_storage_server();
void save_undo_operation(const char* filename, int sentence_num, int word_index, 
                        const char* old_content, const char* username);

int main(int argc, char* argv[]) {
    char* bind_ip = "0.0.0.0";      // Default to bind on all interfaces
    char* nm_ip = "127.0.0.1";      // Default Name Server IP
    int nm_port = DEFAULT_SS_NM_PORT;
    int client_port = DEFAULT_SS_CLIENT_PORT;
    
    // Parse command line arguments
    // Usage: ./storage_server [bind_ip] [nm_ip] [nm_port] [client_port]
    if (argc >= 2) {
        bind_ip = argv[1];           // IP to bind storage server to
    }
    if (argc >= 3) {
        nm_ip = argv[2];             // Name Server IP address
    }
    if (argc >= 4) {
        nm_port = atoi(argv[3]);     // Port for NM communication
    }
    if (argc >= 5) {
        client_port = atoi(argv[4]); // Port for client communication
    }
    
    printf("Starting Storage Server...\n");
    printf("Bind IP: %s, NM IP: %s, NM Port: %d, Client Port: %d\n", 
           bind_ip, nm_ip, nm_port, client_port);
    
    // Initialize logging
    if (init_logging() < 0) {
        fprintf(stderr, "Failed to initialize logging\n");
        return -1;
    }
    
    log_system_event("SS", "STARTUP", "Storage Server starting up");
    
    // Initialize storage server
    if (init_storage_server(bind_ip, nm_ip, nm_port, client_port) < 0) {
        fprintf(stderr, "Failed to initialize Storage Server\n");
        close_logging();
        return -1;
    }
    
    // Handle shutdown signals
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    
    // Register with Name Server
    if (register_with_nm() < 0) {
        fprintf(stderr, "Failed to register with Name Server\n");
        cleanup_storage_server();
        close_logging();
        return -1;
    }
    
    // Discover existing files and register them with Name Server
    // (Must be done after successful registration)
    discover_existing_files();
    
    // Start heartbeat sender
    pthread_t heartbeat_thread;
    pthread_create(&heartbeat_thread, NULL, heartbeat_sender, NULL);
    
    // Start NM connection handler (maintains connection TO NM)
    pthread_t nm_thread;
    pthread_create(&nm_thread, NULL, handle_nm_connection, NULL);
    
    // Start NM listening handler (listens FOR NM connections)
    pthread_t nm_listen_thread;
    pthread_create(&nm_listen_thread, NULL, handle_nm_requests, NULL);
    
    // Start client connection handler
    pthread_t client_thread;
    pthread_create(&client_thread, NULL, handle_client_connections, NULL);
    
    printf("Storage Server is running. Press Ctrl+C to stop.\n");
    
    // Keep main thread alive
    while (ss_server.running) {
        sleep(1);
    }
    
    printf("Waiting for threads to finish...\n");
    
    // Cancel threads and wait briefly
    pthread_cancel(nm_thread);
    pthread_cancel(nm_listen_thread);
    pthread_cancel(client_thread);
    pthread_cancel(heartbeat_thread);
    
    // Give threads a moment to finish
    usleep(500000); // 0.5 seconds
    
    cleanup_storage_server();
    close_logging();
    
    printf("Storage Server shutdown complete.\n");
    return 0;
}

int init_storage_server(const char* bind_ip, const char* nm_ip, int nm_port, int client_port) {
    memset(&ss_server, 0, sizeof(ss_server));
    
    ss_server.nm_port = nm_port;
    ss_server.client_port = client_port;
    strcpy(ss_server.server_ip, bind_ip);    // Store bind IP
    strcpy(ss_server.nm_ip, nm_ip);          // Store Name Server IP
    
    // Create storage directory
    snprintf(ss_server.storage_path, sizeof(ss_server.storage_path), "data/ss_%d", client_port);
    struct stat st = {0};
    if (stat(ss_server.storage_path, &st) == -1) {
        if (mkdir(ss_server.storage_path, 0755) < 0) {
            perror("Failed to create storage directory");
            return -1;
        }
    }
    
    // Initialize mutex
    pthread_mutex_init(&ss_server.ss_mutex, NULL);
    
    // Create client socket for direct client connections
    ss_server.client_socket = create_socket(bind_ip, client_port);
    if (ss_server.client_socket < 0) {
        return -1;
    }
    
    // Create NM listening socket for Name Server connections
    ss_server.nm_listen_socket = create_socket(bind_ip, nm_port);
    if (ss_server.nm_listen_socket < 0) {
        close(ss_server.client_socket);
        return -1;
    }
    
    ss_server.running = 1;
    ss_server.undo_count = 0;
    
    log_system_event("SS", "INIT", "Storage Server initialized successfully");
    return 0;
}

int register_with_nm() {
    // Connect to Name Server
    ss_server.nm_socket = connect_to_server(ss_server.nm_ip, NM_PORT);
    if (ss_server.nm_socket < 0) {
        return -1;
    }
    
    // Get our actual IP address that the Name Server can reach us at
    char our_ip[16];
    if (strcmp(ss_server.server_ip, "0.0.0.0") == 0) {
        // If we're binding to all interfaces, we need to determine our actual IP
        // Use the socket connection to Name Server to find our local IP
        struct sockaddr_in local_addr;
        socklen_t addr_len = sizeof(local_addr);
        if (getsockname(ss_server.nm_socket, (struct sockaddr*)&local_addr, &addr_len) == 0) {
            inet_ntop(AF_INET, &local_addr.sin_addr, our_ip, sizeof(our_ip));
        } else {
            // Fallback: try to get IP from network interfaces
            strcpy(our_ip, "127.0.0.1"); // Last resort fallback
        }
    } else {
        // Use the explicitly specified bind IP
        strcpy(our_ip, ss_server.server_ip);
    }
    
    // Send registration message with explicit IP address
    network_message_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.type = MSG_REGISTER_SS;
    // Include IP address in the registration data: "ip:nm_port:client_port"
    snprintf(msg.data, sizeof(msg.data), "%s:%d:%d", our_ip, ss_server.nm_port, ss_server.client_port);
    
    send_message(ss_server.nm_socket, &msg);
    
    // Wait for registration response to get server ID
    network_message_t response;
    if (receive_message(ss_server.nm_socket, &response) == 0) {
        if (response.type == MSG_RESPONSE && response.error_code == SUCCESS) {
            // Extract server ID from response
            ss_server.server_id = response.ss_id;
            
            log_operation("SS", "INFO", ss_server.nm_ip, NM_PORT, NULL, "REGISTER", 
                         NULL, "Registered with Name Server successfully");
            
            return 0;
        } else {
            log_operation("SS", "ERROR", ss_server.nm_ip, NM_PORT, NULL, "REGISTER", 
                         NULL, "Registration failed - received error response");
            return -1;
        }
    } else {
        log_operation("SS", "ERROR", ss_server.nm_ip, NM_PORT, NULL, "REGISTER", 
                     NULL, "Registration failed - no response from Name Server");
        return -1;
    }
}

void* handle_nm_connection(void* arg) {
    (void)arg;
    
    network_message_t msg;
    
    while (ss_server.running) {
        if (receive_message(ss_server.nm_socket, &msg) < 0) {
            if (ss_server.running) {
                log_operation("SS", "ERROR", NULL, 0, NULL, "NM_CONN", 
                             NULL, "Lost connection to Name Server");
                // Try to reconnect
                close(ss_server.nm_socket);
                sleep(5);
                if (register_with_nm() < 0) {
                    continue;
                }
            }
            break;
        }
        
        log_network_message("SS", "RECV_NM", &msg, "Name Server");
        
        // Process messages from Name Server (mainly heartbeat responses)
        switch (msg.type) {
            case MSG_HEARTBEAT:
                // This is a heartbeat response - just acknowledge it
                log_operation("SS", "INFO", NULL, 0, NULL, "HEARTBEAT_RESP", 
                             NULL, "Heartbeat acknowledged by Name Server");
                break;
            case MSG_RESPONSE:
                // General response from Name Server
                log_operation("SS", "INFO", NULL, 0, NULL, "NM_RESPONSE", 
                             NULL, "Received response from Name Server");
                break;
            case MSG_ERROR:
                log_operation("SS", "WARN", NULL, 0, NULL, "NM_ERROR", 
                             NULL, "Received error from Name Server");
                break;
            case MSG_ACK:
                // Acknowledgment from Name Server
                log_operation("SS", "INFO", NULL, 0, NULL, "NM_ACK", 
                             NULL, "Received acknowledgment from Name Server");
                break;
            case MSG_REGISTER_FILE:
                // File registration confirmation
                log_operation("SS", "INFO", NULL, 0, NULL, "FILE_REG_CONF", 
                             msg.filename, "File registration confirmed by Name Server");
                break;
            case MSG_UPDATE_METADATA:
                // Metadata update confirmation
                log_operation("SS", "INFO", NULL, 0, NULL, "METADATA_CONF", 
                             msg.filename, "Metadata update confirmed by Name Server");
                break;
            case MSG_DISCONNECT:
                // Name Server requesting disconnect
                log_operation("SS", "INFO", NULL, 0, NULL, "NM_DISCONNECT", 
                             NULL, "Name Server requested disconnect");
                ss_server.running = 0;
                break;
            default:
                // Instead of logging as UNKNOWN, just ignore unhandled messages
                // This prevents the infinite loop while maintaining functionality
                log_operation("SS", "DEBUG", NULL, 0, NULL, "NM_MSG_IGNORED", 
                             NULL, "Ignoring unhandled message from Name Server");
                break;
        }
    }
    
    return NULL;
}

void* handle_nm_requests(void* arg) {
    (void)arg;
    
    while (ss_server.running) {
        struct sockaddr_in nm_addr;
        socklen_t addr_len = sizeof(nm_addr);
        
        int nm_fd = accept(ss_server.nm_listen_socket, (struct sockaddr*)&nm_addr, &addr_len);
        if (nm_fd < 0) {
            if (ss_server.running) {
                perror("Accept failed on NM listen socket");
            }
            continue;
        }
        
        char nm_ip[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &nm_addr.sin_addr, nm_ip, INET_ADDRSTRLEN);
        
        // Handle Name Server request
        network_message_t msg;
        if (receive_message(nm_fd, &msg) == 0) {
            log_network_message("SS", "RECV_NM_REQ", &msg, nm_ip);
            
            // Process the message
            switch (msg.type) {
                case MSG_CREATE_FILE:
                    handle_create_file_ss(&msg);
                    // Send ACK back to Name Server
                    {
                        network_message_t ack;
                        memset(&ack, 0, sizeof(ack));
                        ack.type = MSG_ACK;
                        strcpy(ack.filename, msg.filename);
                        send_message(nm_fd, &ack);
                    }
                    break;
                case MSG_DELETE_FILE:
                    handle_delete_file_ss(&msg);
                    // Send ACK back to Name Server
                    {
                        network_message_t ack;
                        memset(&ack, 0, sizeof(ack));
                        ack.type = MSG_ACK;
                        strcpy(ack.filename, msg.filename);
                        send_message(nm_fd, &ack);
                    }
                    break;
                case MSG_READ_FILE:
                    // Handle read request from Name Server (for EXEC command)
                    handle_read_file_ss(nm_fd, &msg);
                    break;
                default:
                    log_operation("SS", "WARN", nm_ip, 0, NULL, "UNKNOWN_NM_REQ", 
                                 msg.filename, "Unknown message type from NM");
                    break;
            }
        }
        
        close(nm_fd);
    }
    
    return NULL;
}

void* handle_client_connections(void* arg) {
    (void)arg;
    
    while (ss_server.running) {
        struct sockaddr_in client_addr;
        socklen_t addr_len = sizeof(client_addr);
        
        int client_fd = accept(ss_server.client_socket, (struct sockaddr*)&client_addr, &addr_len);
        if (client_fd < 0) {
            if (ss_server.running) {
                perror("Accept failed");
            }
            continue;
        }
        
        // Create thread to handle this client
        pthread_t* client_thread = malloc(sizeof(pthread_t));
        int* client_info = malloc(sizeof(int) * 2);
        client_info[0] = client_fd;
        client_info[1] = *(int*)&client_addr;
        
        pthread_create(client_thread, NULL, handle_client_request, client_info);
        pthread_detach(*client_thread);
        free(client_thread);
    }
    
    return NULL;
}

void* handle_client_request(void* arg) {
    int* client_info = (int*)arg;
    int client_fd = client_info[0];
    struct sockaddr_in client_addr = *(struct sockaddr_in*)&client_info[1];
    free(client_info);
    
    char client_ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &client_addr.sin_addr, client_ip, INET_ADDRSTRLEN);
    
    network_message_t msg;
    
    while (ss_server.running) {
        if (receive_message(client_fd, &msg) < 0) {
            break;
        }
        
        log_network_message("SS", "RECV_CLIENT", &msg, client_ip);
        process_client_message(client_fd, &msg);
    }
    
    close(client_fd);
    return NULL;
}

void process_nm_message(network_message_t* msg) {
    switch (msg->type) {
        case MSG_CREATE_FILE:
            handle_create_file_ss(msg);
            break;
        case MSG_DELETE_FILE:
            handle_delete_file_ss(msg);
            break;
        default:
            break;
    }
}

void process_client_message(int client_fd, network_message_t* msg) {
    switch (msg->type) {
        case MSG_READ_FILE:
            handle_read_file_ss(client_fd, msg);
            break;
        case MSG_WRITE_FILE:
            handle_write_file_ss(client_fd, msg);
            break;
        case MSG_STREAM_FILE:
            handle_stream_file_ss(client_fd, msg);
            break;
        case MSG_UNDO:
            handle_undo_ss(client_fd, msg);
            break;
        default:
            {
                network_message_t response;
                memset(&response, 0, sizeof(response));
                response.type = MSG_ERROR;
                response.error_code = ERROR_INVALID_OPERATION;
                strcpy(response.data, "Unsupported operation");
                send_message(client_fd, &response);
            }
            break;
    }
}

void handle_create_file_ss(network_message_t* msg) {
    char* filepath = get_file_path(msg->filename);
    
    // Create empty file
    FILE* file = fopen(filepath, "w");
    if (file) {
        fclose(file);
        
        // Send ACK to Name Server
        network_message_t ack;
        memset(&ack, 0, sizeof(ack));
        ack.type = MSG_ACK;
        strcpy(ack.filename, msg->filename);
        send_message(ss_server.nm_socket, &ack);
        
        log_operation("SS", "INFO", NULL, 0, msg->username, "CREATE", 
                     msg->filename, "File created successfully");
    } else {
        log_operation("SS", "ERROR", NULL, 0, msg->username, "CREATE", 
                     msg->filename, "Failed to create file");
    }
    
    free(filepath);
}

void handle_delete_file_ss(network_message_t* msg) {
    char* filepath = get_file_path(msg->filename);
    
    if (unlink(filepath) == 0) {
        // Send ACK to Name Server
        network_message_t ack;
        memset(&ack, 0, sizeof(ack));
        ack.type = MSG_ACK;
        strcpy(ack.filename, msg->filename);
        send_message(ss_server.nm_socket, &ack);
        
        log_operation("SS", "INFO", NULL, 0, msg->username, "DELETE", 
                     msg->filename, "File deleted successfully");
    } else {
        log_operation("SS", "ERROR", NULL, 0, msg->username, "DELETE", 
                     msg->filename, "Failed to delete file");
    }
    
    free(filepath);
}

void handle_read_file_ss(int client_fd, network_message_t* msg) {
    char* filepath = get_file_path(msg->filename);
    char content[MAX_BUFFER_SIZE];
    
    if (read_file_content(filepath, content, sizeof(content)) >= 0) {
        network_message_t response;
        memset(&response, 0, sizeof(response));
        response.type = MSG_RESPONSE;
        response.error_code = SUCCESS;
        strcpy(response.data, content);
        response.data_len = strlen(content);
        
        send_message(client_fd, &response);
        
        log_operation("SS", "INFO", NULL, 0, msg->username, "READ", 
                     msg->filename, "File read successfully");
    } else {
        network_message_t response;
        memset(&response, 0, sizeof(response));
        response.type = MSG_ERROR;
        response.error_code = ERROR_FILE_NOT_FOUND;
        strcpy(response.data, "Cannot read file");
        
        send_message(client_fd, &response);
        
        log_operation("SS", "ERROR", NULL, 0, msg->username, "READ", 
                     msg->filename, "Failed to read file");
    }
    
    free(filepath);
}

void handle_write_file_ss(int client_fd, network_message_t* msg) {
    char* filepath = get_file_path(msg->filename);
    char content[MAX_BUFFER_SIZE];
    
    // Read current file content
    int bytes_read = read_file_content(filepath, content, sizeof(content));
    if (bytes_read < 0) {
        network_message_t response;
        memset(&response, 0, sizeof(response));
        response.type = MSG_ERROR;
        response.error_code = ERROR_FILE_NOT_FOUND;
        strcpy(response.data, "Cannot read file for writing");
        send_message(client_fd, &response);
        free(filepath);
        return;
    }
    
    // Handle empty file case - initialize with empty content
    if (bytes_read == 0) {
        strcpy(content, "");
    }
    
    // Count sentence delimiters in the content to determine actual sentence boundaries
    int delimiter_count = 0;
    for (int i = 0; content[i]; i++) {
        if (content[i] == '.' || content[i] == '!' || content[i] == '?') {
            delimiter_count++;
        }
    }
    
    // Parse content into sentences using sentence delimiters
    char sentences[1000][MAX_SENTENCE_LEN];
    int sentence_count = 0;
    
    if (strlen(content) > 0) {
        sentence_count = parse_sentence(content, sentences);
    }
    
    // Validate sentence number based on delimiter count logic
    if (msg->sentence_num < 0) {
        network_message_t response;
        memset(&response, 0, sizeof(response));
        response.type = MSG_ERROR;
        response.error_code = ERROR_INVALID_OPERATION;
        strcpy(response.data, "Invalid sentence number (negative)");
        send_message(client_fd, &response);
        free(filepath);
        return;
    }
    
    // CRITICAL FIX: Sentence access based on delimiter count
    // - Empty files: can only access sentence 0
    // - Files with 0 delimiters: can access sentences 0, 1 (0=existing content, 1=new)
    // - Files with N delimiters: can access sentences 0 to N (N complete sentences + potentially 1 incomplete)
    // This means for sentence X to be accessible, there must be at least X delimiters for X > 1
    int max_allowed_sentence;
    if (strlen(content) == 0) {
        max_allowed_sentence = 0;  // Empty file: only sentence 0
    } else if (delimiter_count == 0) {
        max_allowed_sentence = 1;  // No delimiters: sentences 0, 1
    } else {
        max_allowed_sentence = delimiter_count;  // N delimiters: sentences 0 to N
    }
    
    if (msg->sentence_num > max_allowed_sentence) {
        network_message_t response;
        memset(&response, 0, sizeof(response));
        response.type = MSG_ERROR;
        response.error_code = ERROR_SENTENCE_OUT_OF_BOUNDS;
        
        if (strlen(content) == 0) {
            strcpy(response.data, "File is empty. Only sentence 0 is allowed.");
        } else {
            snprintf(response.data, sizeof(response.data), 
                    "Sentence index %d out of range. File has %d delimiter%s, allowing sentences 0-%d. Need %d delimiter%s for sentence %d.", 
                    msg->sentence_num, delimiter_count,
                    delimiter_count == 1 ? "" : "s",
                    max_allowed_sentence,
                    msg->sentence_num,
                    msg->sentence_num == 1 ? "" : "s",
                    msg->sentence_num);
        }
        send_message(client_fd, &response);
        free(filepath);
        return;
    }
    
    // Special case: If word_index is -1, this is just a validation request
    if (msg->word_index == -1) {
        network_message_t response;
        memset(&response, 0, sizeof(response));
        response.type = MSG_RESPONSE;
        response.error_code = SUCCESS;
        strcpy(response.data, "Sentence validation passed");
        send_message(client_fd, &response);
        free(filepath);
        return;
    }
    
    // Ensure we have enough sentences parsed for the requested index
    // If sentence_num equals sentence_count, we're creating a new sentence
    while (msg->sentence_num >= sentence_count && sentence_count < 1000) {
        strcpy(sentences[sentence_count], "");
        sentence_count++;
    }
    
    // Get target sentence
    char* target_sentence = sentences[msg->sentence_num];
    
    // Parse the target sentence into words
    char words[256][MAX_WORD_LEN];
    int word_count = 0;
    
    if (strlen(target_sentence) > 0) {
        char sentence_copy[MAX_SENTENCE_LEN];
        strcpy(sentence_copy, target_sentence);
        
        char* word = strtok(sentence_copy, " ");
        while (word != NULL && word_count < 256) {
            strcpy(words[word_count], word);
            word_count++;
            word = strtok(NULL, " ");
        }
    }
    
    // Validate word index
    if (msg->word_index < 0) {
        network_message_t response;
        memset(&response, 0, sizeof(response));
        response.type = MSG_ERROR;
        response.error_code = ERROR_INVALID_OPERATION;
        strcpy(response.data, "Invalid word index (negative)");
        send_message(client_fd, &response);
        free(filepath);
        return;
    }
    
    // Check if word index is out of range (allow up to word_count + 1 for appending)
    if (msg->word_index > word_count + 1) {
        network_message_t response;
        memset(&response, 0, sizeof(response));
        response.type = MSG_ERROR;
        response.error_code = ERROR_INVALID_OPERATION;
        strcpy(response.data, "Word index out of range");
        send_message(client_fd, &response);
        free(filepath);
        return;
    }
    
    // Save old content for undo - save ENTIRE sentence state before modification
    // This allows UNDO to restore the complete previous sentence, not just individual words
    char old_sentence_content[MAX_SENTENCE_LEN] = "";
    
    if (msg->word_index > 0) {
        // Save the entire current sentence content before any modification
        strcpy(old_sentence_content, target_sentence);
        
        // Save undo operation for the ENTIRE sentence modification
        save_undo_operation(msg->filename, msg->sentence_num, msg->word_index, 
                          old_sentence_content, msg->username);
    }
    
    // Parse the input data which might contain multiple words
    char input_words[256][MAX_WORD_LEN];
    int input_word_count = 0;
    
    char input_copy[MAX_BUFFER_SIZE];
    strcpy(input_copy, msg->data);
    
    char* input_word = strtok(input_copy, " ");
    while (input_word != NULL && input_word_count < 256) {
        strcpy(input_words[input_word_count], input_word);
        input_word_count++;
        input_word = strtok(NULL, " ");
    }
    
    // Handle word insertion/replacement
    if (msg->word_index == 0) {
        // Special case: index 0 means prepend to the sentence
        // Shift existing words right and insert new words at the beginning
        int new_word_count = word_count + input_word_count;
        
        // Shift existing words to make room
        for (int i = word_count - 1; i >= 0; i--) {
            strcpy(words[i + input_word_count], words[i]);
        }
        
        // Insert new words at the beginning
        for (int i = 0; i < input_word_count; i++) {
            strcpy(words[i], input_words[i]);
        }
        
        word_count = new_word_count;
    } else {
        // INSERT (not replace) at the specified word index (1-based)
        int target_pos = msg->word_index - 1; // Convert to 0-based
        
        // If target_pos is beyond current word count, we're appending
        if (target_pos >= word_count) {
            // Appending - just add at the end
            for (int i = 0; i < input_word_count; i++) {
                if (word_count + i < 256) {  // Safety check
                    strcpy(words[word_count + i], input_words[i]);
                }
            }
            word_count += input_word_count;
        } else {
            // Inserting in middle - shift existing words to the right first
            int new_word_count = word_count + input_word_count;
            
            // Shift words from target_pos onwards to make room for new words
            for (int i = word_count - 1; i >= target_pos; i--) {
                if (i + input_word_count < 256) {  // Safety check
                    strcpy(words[i + input_word_count], words[i]);
                }
            }
            
            // Insert the new words at the target position
            for (int i = 0; i < input_word_count; i++) {
                if (target_pos + i < 256) {  // Safety check
                    strcpy(words[target_pos + i], input_words[i]);
                }
            }
            
            word_count = new_word_count;
        }
    }
    
    // Reconstruct the sentence
    char new_sentence[MAX_SENTENCE_LEN] = "";
    for (int i = 0; i < word_count; i++) {
        if (strlen(words[i]) > 0) {
            if (strlen(new_sentence) > 0) {
                strcat(new_sentence, " ");
            }
            strcat(new_sentence, words[i]);
        }
    }
    
    // Update the sentence
    strcpy(sentences[msg->sentence_num], new_sentence);
    
    // Reconstruct the entire document preserving sentence structure
    char new_content[MAX_BUFFER_SIZE] = "";
    for (int i = 0; i < sentence_count; i++) {
        if (strlen(sentences[i]) > 0) {
            if (strlen(new_content) > 0) {
                strcat(new_content, " ");
            }
            strcat(new_content, sentences[i]);
        }
    }
    
    // Write back to file
    if (write_file_content(filepath, new_content) >= 0) {
        network_message_t response;
        memset(&response, 0, sizeof(response));
        response.type = MSG_RESPONSE;
        response.error_code = SUCCESS;
        strcpy(response.data, "Write successful");
        send_message(client_fd, &response);
        
        log_operation("SS", "INFO", NULL, 0, msg->username, "WRITE", 
                     msg->filename, "Word updated successfully");
        
        // Send metadata update
        send_metadata_update(msg->filename, new_content);
    } else {
        network_message_t response;
        memset(&response, 0, sizeof(response));
        response.type = MSG_ERROR;
        response.error_code = ERROR_INVALID_OPERATION;
        strcpy(response.data, "Failed to write file");
        send_message(client_fd, &response);
    }
    
    free(filepath);
}

void handle_stream_file_ss(int client_fd, network_message_t* msg) {
    char* filepath = get_file_path(msg->filename);
    char content[MAX_BUFFER_SIZE];
    
    if (read_file_content(filepath, content, sizeof(content)) >= 0) {
        // Parse content into words
        char* word = strtok(content, " \t\n");
        
        while (word != NULL) {
            network_message_t response;
            memset(&response, 0, sizeof(response));
            response.type = MSG_RESPONSE;
            response.error_code = SUCCESS;
            strcpy(response.data, word);
            
            send_message(client_fd, &response);
            
            // Sleep for streaming delay
            usleep(STREAM_DELAY_MS * 1000);
            
            word = strtok(NULL, " \t\n");
        }
        
        // Send end marker
        network_message_t end_msg;
        memset(&end_msg, 0, sizeof(end_msg));
        end_msg.type = MSG_RESPONSE;
        end_msg.error_code = SUCCESS;
        strcpy(end_msg.data, "STOP");
        send_message(client_fd, &end_msg);
        
        log_operation("SS", "INFO", NULL, 0, msg->username, "STREAM", 
                     msg->filename, "File streamed successfully");
    } else {
        network_message_t response;
        memset(&response, 0, sizeof(response));
        response.type = MSG_ERROR;
        response.error_code = ERROR_FILE_NOT_FOUND;
        strcpy(response.data, "Cannot stream file");
        
        send_message(client_fd, &response);
    }
    
    free(filepath);
}

void handle_undo_ss(int client_fd, network_message_t* msg) {
    pthread_mutex_lock(&ss_server.ss_mutex);
    
    // Find the last operation for this file
    write_operation_t* last_op = NULL;
    int last_index = -1;
    
    for (int i = ss_server.undo_count - 1; i >= 0; i--) {
        if (strcmp(ss_server.undo_stack[i].filename, msg->filename) == 0) {
            last_op = &ss_server.undo_stack[i];
            last_index = i;
            break;
        }
    }
    
    if (!last_op) {
        pthread_mutex_unlock(&ss_server.ss_mutex);
        
        network_message_t response;
        memset(&response, 0, sizeof(response));
        response.type = MSG_ERROR;
        response.error_code = ERROR_INVALID_OPERATION;
        strcpy(response.data, "No operations to undo");
        send_message(client_fd, &response);
        return;
    }
    
    // Read current file content
    char* filepath = get_file_path(msg->filename);
    char current_content[MAX_BUFFER_SIZE];
    
    if (read_file_content(filepath, current_content, sizeof(current_content)) < 0) {
        pthread_mutex_unlock(&ss_server.ss_mutex);
        free(filepath);
        
        network_message_t response;
        memset(&response, 0, sizeof(response));
        response.type = MSG_ERROR;
        response.error_code = ERROR_FILE_NOT_FOUND;
        strcpy(response.data, "Cannot read file for undo");
        send_message(client_fd, &response);
        return;
    }
    
    // Parse current content into sentences
    char sentences[1000][MAX_SENTENCE_LEN];
    int sentence_count = parse_sentence(current_content, sentences);
    
    // Ensure we have enough sentences
    while (last_op->sentence_num >= sentence_count && sentence_count < 1000) {
        strcpy(sentences[sentence_count], "");
        sentence_count++;
    }
    
    // Restore the entire sentence to its previous state
    // The saved content contains the complete previous sentence
    strcpy(sentences[last_op->sentence_num], last_op->content);
    
    // Special case: if restoring to empty content and it was the only sentence,
    // we need to handle the empty file case properly
    if (strlen(last_op->content) == 0 && sentence_count == 1) {
        // This was a write to an empty file, so restore to completely empty
        strcpy(sentences[0], "");
        sentence_count = 0;
    }
    
    // Reconstruct the entire document, skipping empty sentences
    char new_content[MAX_BUFFER_SIZE] = "";
    for (int i = 0; i < sentence_count; i++) {
        if (strlen(sentences[i]) > 0) {
            if (strlen(new_content) > 0) {
                strcat(new_content, " ");
            }
            strcat(new_content, sentences[i]);
        }
    }
    
    // Remove this operation from the stack
    for (int i = last_index; i < ss_server.undo_count - 1; i++) {
        ss_server.undo_stack[i] = ss_server.undo_stack[i + 1];
    }
    ss_server.undo_count--;
    
    pthread_mutex_unlock(&ss_server.ss_mutex);
    
    // Write the restored content back to file
    if (write_file_content(filepath, new_content) >= 0) {
        network_message_t response;
        memset(&response, 0, sizeof(response));
        response.type = MSG_RESPONSE;
        response.error_code = SUCCESS;
        strcpy(response.data, "Undo successful");
        send_message(client_fd, &response);
        
        log_operation("SS", "INFO", NULL, 0, msg->username, "UNDO", 
                     msg->filename, "Undo operation completed successfully");
        
        // Send metadata update
        send_metadata_update(msg->filename, new_content);
    } else {
        network_message_t response;
        memset(&response, 0, sizeof(response));
        response.type = MSG_ERROR;
        response.error_code = ERROR_INVALID_OPERATION;
        strcpy(response.data, "Failed to write restored content");
        send_message(client_fd, &response);
        
        log_operation("SS", "ERROR", NULL, 0, msg->username, "UNDO", 
                     msg->filename, "Failed to write restored content");
    }
    
    free(filepath);
}

char* get_file_path(const char* filename) {
    char* filepath = malloc(MAX_PATH_LEN);
    snprintf(filepath, MAX_PATH_LEN, "%s/%s", ss_server.storage_path, filename);
    return filepath;
}

int read_file_content(const char* filepath, char* buffer, size_t buffer_size) {
    FILE* file = fopen(filepath, "r");
    if (!file) {
        return -1;
    }
    
    size_t bytes_read = fread(buffer, 1, buffer_size - 1, file);
    buffer[bytes_read] = '\0';
    
    fclose(file);
    return bytes_read;
}

int write_file_content(const char* filepath, const char* content) {
    FILE* file = fopen(filepath, "w");
    if (!file) {
        return -1;
    }
    
    size_t bytes_written = fwrite(content, 1, strlen(content), file);
    fclose(file);
    
    return bytes_written;
}

void* heartbeat_sender(void* arg) {
    (void)arg;
    
    while (ss_server.running) {
        network_message_t heartbeat;
        memset(&heartbeat, 0, sizeof(heartbeat));
        heartbeat.type = MSG_HEARTBEAT;
        heartbeat.ss_id = ss_server.server_id;
        
        send_message(ss_server.nm_socket, &heartbeat);
        
        sleep(20);  // Send heartbeat every 20 seconds
    }
    
    return NULL;
}

void save_undo_operation(const char* filename, int sentence_num, int word_index, 
                        const char* old_content, const char* username) {
    pthread_mutex_lock(&ss_server.ss_mutex);
    
    if (ss_server.undo_count < 1000) {
        write_operation_t* op = &ss_server.undo_stack[ss_server.undo_count];
        strcpy(op->filename, filename);
        op->sentence_num = sentence_num;
        op->word_index = word_index;
        strcpy(op->content, old_content);
        strcpy(op->username, username);
        op->timestamp = time(NULL);
        
        ss_server.undo_count++;
    }
    
    pthread_mutex_unlock(&ss_server.ss_mutex);
}

void send_metadata_update(const char* filename, const char* content) {
    if (!filename || !content) return;
    
    // Calculate metadata from content
    int word_count = 0;
    int char_count = strlen(content);
    int sentence_count = 0;
    
    // Count words
    int in_word = 0;
    for (int i = 0; content[i]; i++) {
        if (content[i] != ' ' && content[i] != '\t' && content[i] != '\n' && content[i] != '.' && content[i] != '!' && content[i] != '?') {
            if (!in_word) {
                word_count++;
                in_word = 1;
            }
        } else {
            in_word = 0;
        }
    }
    
    // Count sentences
    char sentences_temp[1000][MAX_SENTENCE_LEN];
    sentence_count = parse_sentence(content, sentences_temp);
    if (sentence_count == 0 && strlen(content) > 0) {
        sentence_count = 1; // At least one sentence if there's content
    }
    
    // Send metadata update to Name Server
    network_message_t metadata_msg;
    memset(&metadata_msg, 0, sizeof(metadata_msg));
    metadata_msg.type = MSG_UPDATE_METADATA;
    strcpy(metadata_msg.filename, filename);
    metadata_msg.ss_id = ss_server.server_id;
    
    // Pack metadata into data field: "word_count:char_count:sentence_count"
    snprintf(metadata_msg.data, sizeof(metadata_msg.data), "%d:%d:%d", 
             word_count, char_count, sentence_count);
    
    // Send to Name Server
    send_message(ss_server.nm_socket, &metadata_msg);
    
    log_operation("SS", "INFO", NULL, 0, NULL, "METADATA_UPDATE", 
                 filename, "Metadata update sent to Name Server");
}

void discover_existing_files() {
    DIR* dir = opendir(ss_server.storage_path);
    if (!dir) {
        log_operation("SS", "WARN", NULL, 0, NULL, "DISCOVER", 
                     NULL, "Storage directory doesn't exist yet - no files to discover");
        return;
    }
    
    struct dirent* entry;
    int files_discovered = 0;
    
    // Collect discovered files first
    typedef struct {
        char filename[MAX_FILENAME_LEN];
        int word_count;
        int char_count;
        int sentence_count;
    } discovered_file_t;
    
    discovered_file_t discovered_files[MAX_FILES_PER_SERVER];
    
    while ((entry = readdir(dir)) != NULL && files_discovered < MAX_FILES_PER_SERVER) {
        if (entry->d_type == DT_REG) { // Regular file
            char* filename = entry->d_name;
            char* filepath = get_file_path(filename);
            
            char content[MAX_BUFFER_SIZE];
            if (read_file_content(filepath, content, sizeof(content)) >= 0) {
                // Calculate metadata from content
                int word_count = 0;
                int char_count = strlen(content);
                int sentence_count = 0;
                
                // Count words
                int in_word = 0;
                for (int i = 0; content[i]; i++) {
                    if (content[i] != ' ' && content[i] != '\t' && content[i] != '\n' && 
                        content[i] != '.' && content[i] != '!' && content[i] != '?') {
                        if (!in_word) {
                            word_count++;
                            in_word = 1;
                        }
                    } else {
                        in_word = 0;
                    }
                }
                
                // Count sentences
                char sentences_temp[1000][MAX_SENTENCE_LEN];
                sentence_count = parse_sentence(content, sentences_temp);
                if (sentence_count == 0 && strlen(content) > 0) {
                    sentence_count = 1; // At least one sentence if there's content
                }
                
                // Store discovered file info
                strcpy(discovered_files[files_discovered].filename, filename);
                discovered_files[files_discovered].word_count = word_count;
                discovered_files[files_discovered].char_count = char_count;
                discovered_files[files_discovered].sentence_count = sentence_count;
                
                files_discovered++;
                
                log_operation("SS", "INFO", NULL, 0, NULL, "DISCOVER", 
                             filename, "File discovered and will be registered with Name Server");
            }
            
            free(filepath);
        }
    }
    
    closedir(dir);
    
    // Now send registration messages to Name Server for each discovered file
    for (int i = 0; i < files_discovered; i++) {
        network_message_t register_msg;
        memset(&register_msg, 0, sizeof(register_msg));
        register_msg.type = MSG_REGISTER_FILE;
        strcpy(register_msg.filename, discovered_files[i].filename);
        strcpy(register_msg.username, "system"); // Default owner for discovered files
        register_msg.ss_id = ss_server.server_id;
        
        // Pack metadata into data field: "word_count:char_count:sentence_count"
        snprintf(register_msg.data, sizeof(register_msg.data), "%d:%d:%d", 
                 discovered_files[i].word_count, 
                 discovered_files[i].char_count, 
                 discovered_files[i].sentence_count);
        
        // Send to Name Server
        send_message(ss_server.nm_socket, &register_msg);
        
        // Wait for acknowledgment
        network_message_t response;
        if (receive_message(ss_server.nm_socket, &response) == 0) {
            if (response.type == MSG_RESPONSE) {
                log_operation("SS", "INFO", NULL, 0, NULL, "FILE_REGISTER", 
                             discovered_files[i].filename, "File registered with Name Server successfully");
            } else {
                log_operation("SS", "WARN", NULL, 0, NULL, "FILE_REGISTER", 
                             discovered_files[i].filename, "Failed to register file with Name Server");
            }
        }
    }
    
    if (files_discovered > 0) {
        char discovery_msg[256];
        snprintf(discovery_msg, sizeof(discovery_msg), "Discovered and registered %d existing files", files_discovered);
        log_system_event("SS", "DISCOVER", discovery_msg);
    } else {
        log_system_event("SS", "DISCOVER", "No existing files found");
    }
}

void cleanup_storage_server() {
    // Sockets are already closed in signal handler, just clean up other resources
    pthread_mutex_destroy(&ss_server.ss_mutex);
    
    printf("Resources cleaned up successfully.\n");
    log_system_event("SS", "SHUTDOWN", "Storage Server shutting down");
}