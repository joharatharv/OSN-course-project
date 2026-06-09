#include "common.h"
#include "trie.h"

// Global Name Server state
typedef struct {
    int server_socket;
    storage_server_t storage_servers[MAX_STORAGE_SERVERS];
    int ss_count;
    client_info_t clients[MAX_CLIENTS];
    int client_count;
    Trie* file_trie;
    pthread_mutex_t nm_mutex;
    int running;
} name_server_t;

static name_server_t nm_server;

// Function prototypes
int init_name_server(const char* bind_ip, int port);
void* handle_connections(void* arg);
void* handle_client_connection(void* arg);
void* handle_ss_connection(void* arg);
void process_client_message(int client_fd, network_message_t* msg, struct sockaddr_in* client_addr);
void process_ss_message(int ss_fd, network_message_t* msg, struct sockaddr_in* ss_addr);
int register_storage_server(network_message_t* msg, struct sockaddr_in* ss_addr);
int register_client(network_message_t* msg, struct sockaddr_in* client_addr, int client_fd);
void handle_create_file(network_message_t* msg, int client_fd);
void handle_delete_file(network_message_t* msg, int client_fd);
void handle_view_files(network_message_t* msg, int client_fd);
void handle_file_info(network_message_t* msg, int client_fd);
void handle_add_access(network_message_t* msg, int client_fd);
void handle_rem_access(network_message_t* msg, int client_fd);
void handle_list_users(network_message_t* msg, int client_fd);
void handle_exec_file(network_message_t* msg, int client_fd);
void handle_request_access(network_message_t* msg, int client_fd);
void handle_view_requests(network_message_t* msg, int client_fd);
void handle_approve_request(network_message_t* msg, int client_fd);
void handle_reject_request(network_message_t* msg, int client_fd);
void send_error_response(int client_fd, error_code_t error_code, const char* message);
void send_success_response(int client_fd, const char* data);
int find_storage_server_for_file(const char* filename);
int find_available_storage_server();
void cleanup_name_server();
void* heartbeat_monitor(void* arg);

// Signal handler for clean shutdown
void signal_handler(int sig) {
    (void)sig;
    printf("\nReceived shutdown signal. Cleaning up...\n");
    nm_server.running = 0;
    
    if (nm_server.server_socket >= 0) {
        close(nm_server.server_socket);
        nm_server.server_socket = -1;
    }
}

// External logging functions
extern int init_logging();
extern void close_logging();
extern void log_operation(const char* component, const char* level, const char* client_ip, 
                         int client_port, const char* username, const char* operation, 
                         const char* filename, const char* result);
extern void log_network_message(const char* component, const char* direction, 
                               network_message_t* msg, const char* peer_info);
extern void log_system_event(const char* component, const char* event_type, const char* details);

int main(int argc, char* argv[]) {
    char* bind_ip = "0.0.0.0";  // Default to bind on all interfaces
    int port = NM_PORT;         // Default port
    
    // Parse command line arguments
    if (argc >= 2) {
        bind_ip = argv[1];  // IP address to bind to
    }
    if (argc >= 3) {
        port = atoi(argv[2]);  // Port to bind to
    }
    
    printf("Starting Name Server on %s:%d...\n", bind_ip, port);
    
    // Initialize logging
    if (init_logging() < 0) {
        fprintf(stderr, "Failed to initialize logging\n");
        return -1;
    }
    
    log_system_event("NM", "STARTUP", "Name Server starting up");
    
    // Initialize name server
    if (init_name_server(bind_ip, port) < 0) {
        fprintf(stderr, "Failed to initialize Name Server\n");
        close_logging();
        return -1;
    }
    
    // Handle shutdown signals
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    
    // Start heartbeat monitor
    pthread_t heartbeat_thread;
    pthread_create(&heartbeat_thread, NULL, heartbeat_monitor, NULL);
    
    // Start connection handler
    pthread_t connection_thread;
    pthread_create(&connection_thread, NULL, handle_connections, NULL);
    
    printf("Name Server is running. Press Ctrl+C to stop.\n");
    
    // Keep main thread alive
    while (nm_server.running) {
        sleep(1);
    }
    
    printf("Waiting for threads to finish...\n");
    
    // Cancel threads and wait briefly
    pthread_cancel(connection_thread);
    pthread_cancel(heartbeat_thread);
    
    // Give threads a moment to finish
    usleep(500000); // 0.5 seconds
    
    cleanup_name_server();
    close_logging();
    
    printf("Name Server shutdown complete.\n");
    return 0;
}

int init_name_server(const char* bind_ip, int port) {
    memset(&nm_server, 0, sizeof(nm_server));
    
    // Initialize mutex
    pthread_mutex_init(&nm_server.nm_mutex, NULL);
    
    // Create file trie for efficient searching
    nm_server.file_trie = create_trie();
    if (!nm_server.file_trie) {
        return -1;
    }
    
    // Create server socket with bind IP
    nm_server.server_socket = create_socket(bind_ip, port);
    if (nm_server.server_socket < 0) {
        destroy_trie(nm_server.file_trie);
        return -1;
    }
    
    nm_server.running = 1;
    
    log_system_event("NM", "INIT", "Name Server initialized successfully");
    return 0;
}

void* handle_connections(void* arg) {
    (void)arg;
    
    while (nm_server.running) {
        struct sockaddr_in client_addr;
        socklen_t addr_len = sizeof(client_addr);
        
        int client_fd = accept(nm_server.server_socket, (struct sockaddr*)&client_addr, &addr_len);
        if (client_fd < 0) {
            if (nm_server.running) {
                perror("Accept failed");
            }
            continue;
        }
        
        // Create thread to handle this connection
        pthread_t* client_thread = malloc(sizeof(pthread_t));
        int* connection_info = malloc(sizeof(int) * 2);
        connection_info[0] = client_fd;
        connection_info[1] = *(int*)&client_addr;  // Store address info
        
        pthread_create(client_thread, NULL, handle_client_connection, connection_info);
        pthread_detach(*client_thread);
        free(client_thread);
    }
    
    return NULL;
}

void* handle_client_connection(void* arg) {
    int* connection_info = (int*)arg;
    int client_fd = connection_info[0];
    struct sockaddr_in client_addr = *(struct sockaddr_in*)&connection_info[1];
    free(connection_info);
    
    network_message_t msg;
    char client_ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &client_addr.sin_addr, client_ip, INET_ADDRSTRLEN);
    
    while (nm_server.running) {
        if (receive_message(client_fd, &msg) < 0) {
            break;
        }
        
        log_network_message("NM", "RECV", &msg, client_ip);
        
        // Determine if this is from a storage server or client
        // Storage server messages: registration, heartbeat, acknowledgments
        if (msg.type == MSG_REGISTER_SS || msg.type == MSG_HEARTBEAT || msg.type == MSG_ACK || msg.type == MSG_UPDATE_METADATA || msg.type == MSG_REGISTER_FILE) {
            process_ss_message(client_fd, &msg, &client_addr);
        } else {
            process_client_message(client_fd, &msg, &client_addr);
        }
    }
    
    close(client_fd);
    return NULL;
}

void process_client_message(int client_fd, network_message_t* msg, struct sockaddr_in* client_addr) {
    switch (msg->type) {
        case MSG_REGISTER_CLIENT:
            register_client(msg, client_addr, client_fd);
            break;
        case MSG_CREATE_FILE:
            handle_create_file(msg, client_fd);
            break;
        case MSG_DELETE_FILE:
            handle_delete_file(msg, client_fd);
            break;
        case MSG_VIEW_FILES:
            handle_view_files(msg, client_fd);
            break;
        case MSG_INFO_FILE:
            handle_file_info(msg, client_fd);
            break;
        case MSG_ADD_ACCESS:
            handle_add_access(msg, client_fd);
            break;
        case MSG_REM_ACCESS:
            handle_rem_access(msg, client_fd);
            break;
        case MSG_LIST_USERS:
            handle_list_users(msg, client_fd);
            break;
        case MSG_EXEC_FILE:
            handle_exec_file(msg, client_fd);
            break;
        case MSG_READ_FILE:
        case MSG_WRITE_FILE:
        case MSG_STREAM_FILE:
        case MSG_UNDO:
            // These require direct SS communication - send SS info to client
            {
                file_metadata_t* file_meta = trie_search(nm_server.file_trie, msg->filename);
                if (!file_meta) {
                    send_error_response(client_fd, ERROR_FILE_NOT_FOUND, "File not found");
                    return;
                }
                
                // Check permissions
                if (!has_access_to_file(file_meta, msg->username, 
                    (msg->type == MSG_WRITE_FILE) ? ACCESS_WRITE : ACCESS_READ)) {
                    send_error_response(client_fd, ERROR_PERMISSION_DENIED, "Access denied");
                    return;
                }
                
                // Find storage server
                storage_server_t* ss = &nm_server.storage_servers[file_meta->ss_id];
                if (!ss->is_online) {
                    send_error_response(client_fd, ERROR_SERVER_UNAVAILABLE, "Storage server unavailable");
                    return;
                }
                
                // Send SS connection info to client
                network_message_t response;
                memset(&response, 0, sizeof(response));
                response.type = MSG_RESPONSE;
                response.error_code = SUCCESS;
                snprintf(response.data, sizeof(response.data), "%s:%d", ss->ip, ss->client_port);
                
                send_message(client_fd, &response);
            }
            break;
        case MSG_REQUEST_ACCESS:
            handle_request_access(msg, client_fd);
            break;
        case MSG_VIEW_REQUESTS:
            handle_view_requests(msg, client_fd);
            break;
        case MSG_APPROVE_REQUEST:
            handle_approve_request(msg, client_fd);
            break;
        case MSG_REJECT_REQUEST:
            handle_reject_request(msg, client_fd);
            break;
        default:
            {
                // Instead of sending error responses for unknown message types,
                // just log and ignore to prevent infinite message loops
                log_operation("NM", "DEBUG", NULL, 0, NULL, "CLIENT_MSG_IGNORED", 
                             NULL, "Ignoring unhandled message from client");
            }
            break;
    }
}

void process_ss_message(int ss_fd, network_message_t* msg, struct sockaddr_in* ss_addr) {
    switch (msg->type) {
        case MSG_REGISTER_SS:
            {
                int ss_id = register_storage_server(msg, ss_addr);
                
                // Send acknowledgment back to Storage Server
                network_message_t response;
                memset(&response, 0, sizeof(response));
                if (ss_id >= 0) {
                    response.type = MSG_RESPONSE;
                    response.error_code = SUCCESS;
                    response.ss_id = ss_id;
                    strcpy(response.data, "Registration successful");
                } else {
                    response.type = MSG_ERROR;
                    response.error_code = ERROR_SERVER_UNAVAILABLE;
                    strcpy(response.data, "Registration failed");
                }
                send_message(ss_fd, &response);
            }
            break;
        case MSG_ACK:
            // Handle acknowledgments from storage servers
            log_operation("NM", "INFO", NULL, 0, NULL, "SS_ACK", msg->filename, "Operation completed");
            break;
        case MSG_HEARTBEAT:
            {
                // Update heartbeat timestamp
                int found = 0;
                for (int i = 0; i < nm_server.ss_count; i++) {
                    if (nm_server.storage_servers[i].id == msg->ss_id) {
                        nm_server.storage_servers[i].last_heartbeat = time(NULL);
                        nm_server.storage_servers[i].is_online = 1; // Ensure it's marked online
                        found = 1;
                        break;
                    }
                }
                
                // Send heartbeat acknowledgment back to Storage Server
                network_message_t response;
                memset(&response, 0, sizeof(response));
                response.type = MSG_RESPONSE;
                response.error_code = SUCCESS;
                response.ss_id = msg->ss_id;
                strcpy(response.data, "Heartbeat acknowledged");
                send_message(ss_fd, &response);
                
                if (found) {
                    log_operation("NM", "INFO", NULL, 0, NULL, "HEARTBEAT_ACK", 
                                 NULL, "Heartbeat acknowledged");
                } else {
                    log_operation("NM", "WARN", NULL, 0, NULL, "HEARTBEAT_UNKNOWN", 
                                 NULL, "Heartbeat from unknown storage server");
                }
            }
            break;
        case MSG_UPDATE_METADATA:
            {
                // Handle metadata update from storage server
                file_metadata_t* file_meta = trie_search(nm_server.file_trie, msg->filename);
                if (file_meta) {
                    // Parse metadata from data field: "word_count:char_count:sentence_count"
                    int word_count, char_count, sentence_count;
                    if (sscanf(msg->data, "%d:%d:%d", &word_count, &char_count, &sentence_count) == 3) {
                        file_meta->word_count = word_count;
                        file_meta->char_count = char_count;
                        file_meta->sentence_count = sentence_count;
                        file_meta->last_modified = time(NULL);
                        
                        log_operation("NM", "INFO", NULL, 0, NULL, "METADATA_UPDATE", 
                                     msg->filename, "File metadata updated successfully");
                    } else {
                        log_operation("NM", "WARN", NULL, 0, NULL, "METADATA_UPDATE", 
                                     msg->filename, "Failed to parse metadata");
                    }
                } else {
                    log_operation("NM", "WARN", NULL, 0, NULL, "METADATA_UPDATE", 
                                 msg->filename, "File not found for metadata update");
                }
                
                // Send acknowledgment back to Storage Server
                network_message_t response;
                memset(&response, 0, sizeof(response));
                response.type = MSG_RESPONSE;
                response.error_code = SUCCESS;
                strcpy(response.data, "Metadata update acknowledged");
                send_message(ss_fd, &response);
            }
            break;
        case MSG_REGISTER_FILE:
            {
                // Handle file registration from storage server during startup
                // Check if file already exists
                if (trie_search(nm_server.file_trie, msg->filename)) {
                    log_operation("NM", "WARN", NULL, 0, NULL, "FILE_REGISTER", 
                                 msg->filename, "File already registered");
                } else {
                    // Create file metadata for discovered file (dynamically allocated)
                    file_metadata_t* metadata = (file_metadata_t*)malloc(sizeof(file_metadata_t));
                    if (!metadata) {
                        log_operation("NM", "ERROR", NULL, 0, NULL, "FILE_REGISTER", 
                                     msg->filename, "Memory allocation failed");
                        break;
                    }
                    
                    memset(metadata, 0, sizeof(file_metadata_t));
                    strcpy(metadata->filename, msg->filename);
                    strcpy(metadata->owner, msg->username);
                    
                    // Parse metadata from data field: "word_count:char_count:sentence_count"
                    int word_count, char_count, sentence_count;
                    if (sscanf(msg->data, "%d:%d:%d", &word_count, &char_count, &sentence_count) == 3) {
                        metadata->word_count = word_count;
                        metadata->char_count = char_count;
                        metadata->sentence_count = sentence_count;
                    } else {
                        metadata->word_count = 0;
                        metadata->char_count = 0;
                        metadata->sentence_count = 0;
                    }
                    
                    metadata->created_time = time(NULL);
                    metadata->last_accessed = time(NULL);
                    metadata->last_modified = time(NULL);
                    metadata->access_count = 0;
                    metadata->request_count = 0;
                    metadata->ss_id = msg->ss_id;
                    pthread_mutex_init(&metadata->file_mutex, NULL);
                    memset(metadata->locked_sentences, 0, sizeof(metadata->locked_sentences));
                    
                    // Insert into trie
                    trie_insert(nm_server.file_trie, msg->filename, metadata);
                    
                    log_operation("NM", "INFO", NULL, 0, NULL, "FILE_REGISTER", 
                                 msg->filename, "Discovered file registered successfully");
                }
                
                // Send acknowledgment back to Storage Server
                network_message_t response;
                memset(&response, 0, sizeof(response));
                response.type = MSG_RESPONSE;
                response.error_code = SUCCESS;
                strcpy(response.data, "File registration acknowledged");
                send_message(ss_fd, &response);
            }
            break;
        default:
            {
                // Instead of sending error responses for unknown message types,
                // just log and ignore to prevent infinite message loops
                log_operation("NM", "DEBUG", NULL, 0, NULL, "SS_MSG_IGNORED", 
                             NULL, "Ignoring unhandled message from storage server");
            }
            break;
    }
}

int register_storage_server(network_message_t* msg, struct sockaddr_in* ss_addr) {
    pthread_mutex_lock(&nm_server.nm_mutex);
    
    if (nm_server.ss_count >= MAX_STORAGE_SERVERS) {
        pthread_mutex_unlock(&nm_server.nm_mutex);
        return -1;
    }
    
    storage_server_t* ss = &nm_server.storage_servers[nm_server.ss_count];
    ss->id = nm_server.ss_count;
    
    // Parse SS info from message data: "ip:nm_port:client_port"
    char ss_ip[16];
    int nm_port, client_port;
    if (sscanf(msg->data, "%15[^:]:%d:%d", ss_ip, &nm_port, &client_port) == 3) {
        // Use the explicit IP address provided by the Storage Server
        strcpy(ss->ip, ss_ip);
        ss->nm_port = nm_port;
        ss->client_port = client_port;
    } else {
        // Fallback to old format for backward compatibility: "nm_port:client_port"
        if (sscanf(msg->data, "%d:%d", &ss->nm_port, &ss->client_port) == 2) {
            // Use the connection source IP as fallback
            inet_ntop(AF_INET, &ss_addr->sin_addr, ss->ip, sizeof(ss->ip));
        } else {
            pthread_mutex_unlock(&nm_server.nm_mutex);
            return -1;
        }
    }
    
    ss->is_online = 1;
    ss->last_heartbeat = time(NULL);
    ss->file_count = 0;
    pthread_mutex_init(&ss->ss_mutex, NULL);
    
    nm_server.ss_count++;
    
    pthread_mutex_unlock(&nm_server.nm_mutex);
    
    log_operation("NM", "INFO", ss->ip, ss->client_port, NULL, "SS_REGISTER", 
                 NULL, "Storage server registered");
    
    return ss->id;
}

int register_client(network_message_t* msg, struct sockaddr_in* client_addr, int client_fd) {
    pthread_mutex_lock(&nm_server.nm_mutex);
    
    if (nm_server.client_count >= MAX_CLIENTS) {
        pthread_mutex_unlock(&nm_server.nm_mutex);
        send_error_response(client_fd, ERROR_SERVER_UNAVAILABLE, "Maximum clients reached");
        return -1;
    }
    
    client_info_t* client = &nm_server.clients[nm_server.client_count];
    client->id = nm_server.client_count;
    strcpy(client->username, msg->username);
    inet_ntop(AF_INET, &client_addr->sin_addr, client->ip, sizeof(client->ip));
    
    // Parse client port from message data
    sscanf(msg->data, "%d", &client->port);
    
    client->socket_fd = client_fd;
    client->is_connected = 1;
    client->connect_time = time(NULL);
    
    nm_server.client_count++;
    
    pthread_mutex_unlock(&nm_server.nm_mutex);
    
    // Send success response
    send_success_response(client_fd, "Registration successful");
    
    log_operation("NM", "INFO", client->ip, client->port, client->username, 
                 "CLIENT_REGISTER", NULL, "Client registered");
    
    return client->id;
}

void handle_create_file(network_message_t* msg, int client_fd) {
    // Validate filename
    if (validate_filename(msg->filename) != SUCCESS) {
        send_error_response(client_fd, ERROR_INVALID_OPERATION, "Invalid filename");
        return;
    }
    
    // Check if file already exists
    if (trie_search(nm_server.file_trie, msg->filename)) {
        send_error_response(client_fd, ERROR_FILE_EXISTS, "File already exists");
        return;
    }
    
    // Find available storage server
    int ss_id = find_available_storage_server();
    if (ss_id < 0) {
        send_error_response(client_fd, ERROR_SERVER_UNAVAILABLE, "No storage servers available");
        return;
    }
    
    // Create file metadata (dynamically allocated)
    file_metadata_t* metadata = (file_metadata_t*)malloc(sizeof(file_metadata_t));
    if (!metadata) {
        send_error_response(client_fd, ERROR_SERVER_UNAVAILABLE, "Memory allocation failed");
        return;
    }
    
    memset(metadata, 0, sizeof(file_metadata_t));
    strcpy(metadata->filename, msg->filename);
    strcpy(metadata->owner, msg->username);
    metadata->word_count = 0;
    metadata->char_count = 0;
    metadata->sentence_count = 0;
    metadata->created_time = time(NULL);
    metadata->last_accessed = time(NULL);
    metadata->last_modified = time(NULL);
    metadata->access_count = 0;
    metadata->request_count = 0;
    metadata->ss_id = ss_id;
    pthread_mutex_init(&metadata->file_mutex, NULL);
    memset(metadata->locked_sentences, 0, sizeof(metadata->locked_sentences));
    
    // Insert into trie
    trie_insert(nm_server.file_trie, msg->filename, metadata);
    
    // Forward create request to storage server
    storage_server_t* ss = &nm_server.storage_servers[ss_id];
    int ss_socket = connect_to_server(ss->ip, ss->nm_port);
    if (ss_socket >= 0) {
        send_message(ss_socket, msg);
        close(ss_socket);
        
        send_success_response(client_fd, "File created successfully");
        log_operation("NM", "INFO", NULL, 0, msg->username, "CREATE", msg->filename, "Success");
    } else {
        send_error_response(client_fd, ERROR_SERVER_UNAVAILABLE, "Cannot connect to storage server");
        log_operation("NM", "ERROR", NULL, 0, msg->username, "CREATE", msg->filename, "SS connection failed");
    }
}

void handle_view_files(network_message_t* msg, int client_fd) {
    char file_list[MAX_BUFFER_SIZE] = "";
    char temp_files[MAX_FILES_PER_SERVER][MAX_FILENAME_LEN];
    int file_count = 0;
    
    // Check flags
    int show_all = (strstr(msg->flags, "a") != NULL);
    int show_details = (strstr(msg->flags, "l") != NULL);
    
    if (show_all) {
        // Show all files
        file_count = trie_get_all_files(nm_server.file_trie, temp_files, MAX_FILES_PER_SERVER);
    } else {
        // Show only files user has access to
        trie_get_files_with_access(nm_server.file_trie, msg->username, temp_files, MAX_FILES_PER_SERVER, &file_count);
    }
    
    for (int i = 0; i < file_count; i++) {
        if (show_details) {
            file_metadata_t* meta = trie_search(nm_server.file_trie, temp_files[i]);
            if (meta) {
                char file_info[512];
                snprintf(file_info, sizeof(file_info), 
                        "%s | Owner: %s | Words: %d | Chars: %d | Modified: %s\n",
                        temp_files[i], meta->owner, meta->word_count, meta->char_count,
                        ctime(&meta->last_modified));
                strncat(file_list, file_info, sizeof(file_list) - strlen(file_list) - 1);
            }
        } else {
            strncat(file_list, temp_files[i], sizeof(file_list) - strlen(file_list) - 1);
            strncat(file_list, "\n", sizeof(file_list) - strlen(file_list) - 1);
        }
    }
    
    send_success_response(client_fd, file_list);
    log_operation("NM", "INFO", NULL, 0, msg->username, "VIEW", NULL, "File list sent");
}

void send_error_response(int client_fd, error_code_t error_code, const char* message) {
    network_message_t response;
    memset(&response, 0, sizeof(response));
    response.type = MSG_ERROR;
    response.error_code = error_code;
    strcpy(response.data, message);
    
    send_message(client_fd, &response);
}

void send_success_response(int client_fd, const char* data) {
    network_message_t response;
    memset(&response, 0, sizeof(response));
    response.type = MSG_RESPONSE;
    response.error_code = SUCCESS;
    strcpy(response.data, data);
    
    send_message(client_fd, &response);
}

int find_available_storage_server() {
    // Simple round-robin selection for now
    static int last_selected = -1;
    
    for (int i = 0; i < nm_server.ss_count; i++) {
        int index = (last_selected + 1 + i) % nm_server.ss_count;
        if (nm_server.storage_servers[index].is_online) {
            last_selected = index;
            return index;
        }
    }
    
    return -1;  // No available servers
}

void* heartbeat_monitor(void* arg) {
    (void)arg;
    
    while (nm_server.running) {
        time_t current_time = time(NULL);
        
        for (int i = 0; i < nm_server.ss_count; i++) {
            storage_server_t* ss = &nm_server.storage_servers[i];
            // Give more time before marking offline - heartbeat is sent every 20 seconds
            // so allow 45 seconds before marking as offline to account for network delays
            if (ss->is_online && (current_time - ss->last_heartbeat) > 45) {
                ss->is_online = 0;
                log_operation("NM", "WARN", ss->ip, ss->client_port, NULL, 
                             "SS_TIMEOUT", NULL, "Storage server marked offline");
            }
        }
        
        sleep(15);  // Check every 15 seconds
    }
    
    return NULL;
}

void cleanup_name_server() {
    // Close server socket if not already closed
    if (nm_server.server_socket >= 0) {
        close(nm_server.server_socket);
        nm_server.server_socket = -1;
    }
    
    // Clean up trie
    if (nm_server.file_trie) {
        destroy_trie(nm_server.file_trie);
        nm_server.file_trie = NULL;
    }
    
    // Clean up mutex
    pthread_mutex_destroy(&nm_server.nm_mutex);
    
    printf("Resources cleaned up successfully.\n");
}

void handle_delete_file(network_message_t* msg, int client_fd) {
    // Check if file exists
    file_metadata_t* file_meta = trie_search(nm_server.file_trie, msg->filename);
    if (!file_meta) {
        send_error_response(client_fd, ERROR_FILE_NOT_FOUND, "File not found");
        return;
    }
    
    // Check if user is owner
    if (strcmp(file_meta->owner, msg->username) != 0) {
        send_error_response(client_fd, ERROR_PERMISSION_DENIED, "Only file owner can delete");
        return;
    }
    
    // Forward delete request to storage server
    storage_server_t* ss = &nm_server.storage_servers[file_meta->ss_id];
    if (!ss->is_online) {
        send_error_response(client_fd, ERROR_SERVER_UNAVAILABLE, "Storage server unavailable");
        return;
    }
    
    int ss_socket = connect_to_server(ss->ip, ss->nm_port);
    if (ss_socket >= 0) {
        send_message(ss_socket, msg);
        close(ss_socket);
        
        // Remove from trie (trie will handle freeing metadata if needed)
        trie_delete(nm_server.file_trie, msg->filename);
        
        // Free the metadata
        pthread_mutex_destroy(&file_meta->file_mutex);
        free(file_meta);
        
        send_success_response(client_fd, "File deleted successfully");
        log_operation("NM", "INFO", NULL, 0, msg->username, "DELETE", msg->filename, "Success");
    } else {
        send_error_response(client_fd, ERROR_SERVER_UNAVAILABLE, "Cannot connect to storage server");
    }
}

void handle_file_info(network_message_t* msg, int client_fd) {
    file_metadata_t* file_meta = trie_search(nm_server.file_trie, msg->filename);
    if (!file_meta) {
        send_error_response(client_fd, ERROR_FILE_NOT_FOUND, "File not found");
        return;
    }
    
    // Check access
    if (!has_access_to_file(file_meta, msg->username, ACCESS_READ)) {
        send_error_response(client_fd, ERROR_PERMISSION_DENIED, "Access denied");
        return;
    }
    
    // Format timestamps
    char created_time[32], modified_time[32], accessed_time[32];
    struct tm* tm_info;
    
    tm_info = localtime(&file_meta->created_time);
    strftime(created_time, sizeof(created_time), "%Y-%m-%d %H:%M", tm_info);
    
    tm_info = localtime(&file_meta->last_modified);
    strftime(modified_time, sizeof(modified_time), "%Y-%m-%d %H:%M", tm_info);
    
    tm_info = localtime(&file_meta->last_accessed);
    strftime(accessed_time, sizeof(accessed_time), "%Y-%m-%d %H:%M", tm_info);
    
    // Calculate file size (approximate based on character count)
    int file_size = file_meta->char_count;
    
    // Build access list showing all users with access
    char access_list[512] = "";
    
    // Always show owner first with RW access
    snprintf(access_list, sizeof(access_list), "%s (RW)", file_meta->owner);
    
    // Add other users from access list
    for (int i = 0; i < file_meta->access_count; i++) {
        char user_access[64];
        const char* access_type = (file_meta->access_list[i].access == ACCESS_READ) ? "R" : "RW";
        snprintf(user_access, sizeof(user_access), ", %s (%s)", 
                file_meta->access_list[i].username, access_type);
        
        // Check if we have space to add this user
        if (strlen(access_list) + strlen(user_access) < sizeof(access_list) - 1) {
            strcat(access_list, user_access);
        }
    }
    
    // Format the response in the expected format
    char info[MAX_BUFFER_SIZE];
    snprintf(info, sizeof(info),
             "File: %s\n"
             "Owner: %s\n" 
             "Created: %s\n"
             "Last Modified: %s\n"
             "Size: %d bytes\n"
             "Access: %s\n"
             "Last Accessed: %s by %s",
             file_meta->filename,
             file_meta->owner,
             created_time,
             modified_time,
             file_size,
             access_list,
             accessed_time,
             msg->username);
    
    // Update last accessed time
    file_meta->last_accessed = time(NULL);
    
    send_success_response(client_fd, info);
    log_operation("NM", "INFO", NULL, 0, msg->username, "INFO", msg->filename, "Success");
}

void handle_add_access(network_message_t* msg, int client_fd) {
    file_metadata_t* file_meta = trie_search(nm_server.file_trie, msg->filename);
    if (!file_meta) {
        send_error_response(client_fd, ERROR_FILE_NOT_FOUND, "File not found");
        return;
    }
    
    // Check if user is owner
    if (strcmp(file_meta->owner, msg->username) != 0) {
        send_error_response(client_fd, ERROR_PERMISSION_DENIED, "Only file owner can modify access");
        return;
    }
    
    // Parse target username from data
    char target_user[MAX_USERNAME_LEN];
    if (sscanf(msg->data, "%63s", target_user) != 1) {
        send_error_response(client_fd, ERROR_INVALID_OPERATION, "Invalid username");
        return;
    }
    
    // Check if user already has access
    for (int i = 0; i < file_meta->access_count; i++) {
        if (strcmp(file_meta->access_list[i].username, target_user) == 0) {
            file_meta->access_list[i].access = msg->access_type;
            send_success_response(client_fd, "Access updated successfully");
            return;
        }
    }
    
    // Add new access entry
    if (file_meta->access_count < MAX_USERS) {
        strcpy(file_meta->access_list[file_meta->access_count].username, target_user);
        file_meta->access_list[file_meta->access_count].access = msg->access_type;
        file_meta->access_count++;
        
        send_success_response(client_fd, "Access added successfully");
        log_operation("NM", "INFO", NULL, 0, msg->username, "ADD_ACCESS", msg->filename, "Success");
    } else {
        send_error_response(client_fd, ERROR_STORAGE_FULL, "Maximum access entries reached");
    }
}

void handle_rem_access(network_message_t* msg, int client_fd) {
    file_metadata_t* file_meta = trie_search(nm_server.file_trie, msg->filename);
    if (!file_meta) {
        send_error_response(client_fd, ERROR_FILE_NOT_FOUND, "File not found");
        return;
    }
    
    // Check if user is owner
    if (strcmp(file_meta->owner, msg->username) != 0) {
        send_error_response(client_fd, ERROR_PERMISSION_DENIED, "Only file owner can modify access");
        return;
    }
    
    // Parse target username from data
    char target_user[MAX_USERNAME_LEN];
    if (sscanf(msg->data, "%63s", target_user) != 1) {
        send_error_response(client_fd, ERROR_INVALID_OPERATION, "Invalid username");
        return;
    }
    
    // Find and remove access entry
    for (int i = 0; i < file_meta->access_count; i++) {
        if (strcmp(file_meta->access_list[i].username, target_user) == 0) {
            // Shift remaining entries
            for (int j = i; j < file_meta->access_count - 1; j++) {
                file_meta->access_list[j] = file_meta->access_list[j + 1];
            }
            file_meta->access_count--;
            
            send_success_response(client_fd, "Access removed successfully");
            log_operation("NM", "INFO", NULL, 0, msg->username, "REM_ACCESS", msg->filename, "Success");
            return;
        }
    }
    
    send_error_response(client_fd, ERROR_INVALID_USER, "User does not have access to this file");
}

void handle_list_users(network_message_t* msg, int client_fd) {
    char user_list[MAX_BUFFER_SIZE] = "";
    char unique_users[MAX_CLIENTS][MAX_USERNAME_LEN];
    int unique_count = 0;
    
    pthread_mutex_lock(&nm_server.nm_mutex);
    
    // Collect unique usernames
    for (int i = 0; i < nm_server.client_count; i++) {
        if (nm_server.clients[i].is_connected) {
            // Check if this username is already in the unique list
            int already_exists = 0;
            for (int j = 0; j < unique_count; j++) {
                if (strcmp(unique_users[j], nm_server.clients[i].username) == 0) {
                    already_exists = 1;
                    break;
                }
            }
            
            // If not already in list, add it
            if (!already_exists && unique_count < MAX_CLIENTS) {
                strcpy(unique_users[unique_count], nm_server.clients[i].username);
                unique_count++;
            }
        }
    }
    
    pthread_mutex_unlock(&nm_server.nm_mutex);
    
    // Build the response string with unique usernames
    for (int i = 0; i < unique_count; i++) {
        strncat(user_list, "--> ", sizeof(user_list) - strlen(user_list) - 1);
        strncat(user_list, unique_users[i], sizeof(user_list) - strlen(user_list) - 1);
        strncat(user_list, "\n", sizeof(user_list) - strlen(user_list) - 1);
    }
    
    send_success_response(client_fd, user_list);
    log_operation("NM", "INFO", NULL, 0, msg->username, "LIST_USERS", NULL, "Success");
}

void handle_exec_file(network_message_t* msg, int client_fd) {
    file_metadata_t* file_meta = trie_search(nm_server.file_trie, msg->filename);
    if (!file_meta) {
        send_error_response(client_fd, ERROR_FILE_NOT_FOUND, "File not found");
        return;
    }
    
    // Check read access
    if (!has_access_to_file(file_meta, msg->username, ACCESS_READ)) {
        send_error_response(client_fd, ERROR_PERMISSION_DENIED, "Access denied");
        return;
    }
    
    // Get file content from storage server
    storage_server_t* ss = &nm_server.storage_servers[file_meta->ss_id];
    if (!ss->is_online) {
        send_error_response(client_fd, ERROR_SERVER_UNAVAILABLE, "Storage server unavailable");
        return;
    }
    
    int ss_socket = connect_to_server(ss->ip, ss->nm_port);
    if (ss_socket >= 0) {
        network_message_t read_msg;
        memset(&read_msg, 0, sizeof(read_msg));
        read_msg.type = MSG_READ_FILE;
        strcpy(read_msg.filename, msg->filename);
        
        send_message(ss_socket, &read_msg);
        
        network_message_t response;
        if (receive_message(ss_socket, &response) == 0 && response.type == MSG_RESPONSE) {
            // Execute the file content as shell commands
            FILE* pipe = popen(response.data, "r");
            if (pipe) {
                char output[MAX_BUFFER_SIZE] = "";
                char line[256];
                while (fgets(line, sizeof(line), pipe)) {
                    strncat(output, line, sizeof(output) - strlen(output) - 1);
                }
                pclose(pipe);
                
                send_success_response(client_fd, output);
                log_operation("NM", "INFO", NULL, 0, msg->username, "EXEC", msg->filename, "Success");
            } else {
                send_error_response(client_fd, ERROR_INVALID_OPERATION, "Failed to execute commands");
            }
        } else {
            send_error_response(client_fd, ERROR_FILE_NOT_FOUND, "Cannot read file for execution");
        }
        
        close(ss_socket);
    } else {
        send_error_response(client_fd, ERROR_SERVER_UNAVAILABLE, "Cannot connect to storage server");
    }
}

// ========== BONUS FEATURE: ACCESS REQUESTS ==========

void handle_request_access(network_message_t* msg, int client_fd) {
    file_metadata_t* file_meta = trie_search(nm_server.file_trie, msg->filename);
    if (!file_meta) {
        send_error_response(client_fd, ERROR_FILE_NOT_FOUND, "File not found");
        return;
    }
    
    // Check if already has access
    if (has_access_to_file(file_meta, msg->username, ACCESS_READ)) {
        send_error_response(client_fd, ERROR_INVALID_OPERATION, "User already has access");
        return;
    }
    
    // Check if request already exists
    for (int i = 0; i < file_meta->request_count; i++) {
        if (strcmp(file_meta->pending_requests[i].requester, msg->username) == 0) {
            send_error_response(client_fd, ERROR_INVALID_OPERATION, "Access request already pending");
            return;
        }
    }
    
    // Add request to pending list
    if (file_meta->request_count >= MAX_USERS) {
        send_error_response(client_fd, ERROR_SERVER_UNAVAILABLE, "Too many pending requests");
        return;
    }
    
    access_request_t* req = &file_meta->pending_requests[file_meta->request_count];
    strcpy(req->filename, msg->filename);
    strcpy(req->requester, msg->username);
    req->requested_access = ACCESS_READ;
    req->request_time = time(NULL);
    file_meta->request_count++;
    
    send_success_response(client_fd, "Access request submitted successfully");
    log_operation("NM", "INFO", NULL, 0, msg->username, "REQUEST_ACCESS", msg->filename, "Success");
}

void handle_view_requests(network_message_t* msg, int client_fd) {
    char request_list[MAX_BUFFER_SIZE] = "";
    char all_files[1000][MAX_FILENAME_LEN];
    
    pthread_mutex_lock(&nm_server.nm_mutex);
    
    // Get all files from trie
    int file_count = trie_get_all_files(nm_server.file_trie, all_files, 1000);
    
    // Search through all files to find ones owned by this user with pending requests
    for (int i = 0; i < file_count; i++) {
        file_metadata_t* file_meta = trie_search(nm_server.file_trie, all_files[i]);
        if (file_meta && strcmp(file_meta->owner, msg->username) == 0 && 
            file_meta->request_count > 0) {
            // This file has pending requests and user is owner
            for (int m = 0; m < file_meta->request_count; m++) {
                access_request_t* req = &file_meta->pending_requests[m];
                char line[256];
                snprintf(line, sizeof(line), "File: %s | Requester: %s | Type: READ\n",
                        req->filename, req->requester);
                strncat(request_list, line, sizeof(request_list) - strlen(request_list) - 1);
            }
        }
    }
    
    pthread_mutex_unlock(&nm_server.nm_mutex);
    
    send_success_response(client_fd, request_list);
    log_operation("NM", "INFO", NULL, 0, msg->username, "VIEW_REQUESTS", NULL, "Success");
}

void handle_approve_request(network_message_t* msg, int client_fd) {
    file_metadata_t* file_meta = trie_search(nm_server.file_trie, msg->filename);
    if (!file_meta) {
        send_error_response(client_fd, ERROR_FILE_NOT_FOUND, "File not found");
        return;
    }
    
    // Check if user is owner
    if (strcmp(file_meta->owner, msg->username) != 0) {
        send_error_response(client_fd, ERROR_PERMISSION_DENIED, "Only owner can approve requests");
        return;
    }
    
    // Find the request from the specified user (in msg->data)
    char* requester = msg->data;
    int request_index = -1;
    for (int i = 0; i < file_meta->request_count; i++) {
        if (strcmp(file_meta->pending_requests[i].requester, requester) == 0) {
            request_index = i;
            break;
        }
    }
    
    if (request_index == -1) {
        send_error_response(client_fd, ERROR_FILE_NOT_FOUND, "No pending request from that user");
        return;
    }
    
    // Add read access to the requester
    if (file_meta->access_count >= MAX_USERS) {
        send_error_response(client_fd, ERROR_SERVER_UNAVAILABLE, "User limit reached");
        return;
    }
    
    strcpy(file_meta->access_list[file_meta->access_count].username, requester);
    file_meta->access_list[file_meta->access_count].access = ACCESS_READ;
    file_meta->access_count++;
    
    // Remove the request from pending list
    for (int i = request_index; i < file_meta->request_count - 1; i++) {
        file_meta->pending_requests[i] = file_meta->pending_requests[i + 1];
    }
    file_meta->request_count--;
    
    send_success_response(client_fd, "Access request approved");
    log_operation("NM", "INFO", NULL, 0, msg->username, "APPROVE_REQUEST", msg->filename, "Success");
}

void handle_reject_request(network_message_t* msg, int client_fd) {
    file_metadata_t* file_meta = trie_search(nm_server.file_trie, msg->filename);
    if (!file_meta) {
        send_error_response(client_fd, ERROR_FILE_NOT_FOUND, "File not found");
        return;
    }
    
    // Check if user is owner
    if (strcmp(file_meta->owner, msg->username) != 0) {
        send_error_response(client_fd, ERROR_PERMISSION_DENIED, "Only owner can reject requests");
        return;
    }
    
    // Find the request from the specified user (in msg->data)
    char* requester = msg->data;
    int request_index = -1;
    for (int i = 0; i < file_meta->request_count; i++) {
        if (strcmp(file_meta->pending_requests[i].requester, requester) == 0) {
            request_index = i;
            break;
        }
    }
    
    if (request_index == -1) {
        send_error_response(client_fd, ERROR_FILE_NOT_FOUND, "No pending request from that user");
        return;
    }
    
    // Remove the request from pending list
    for (int i = request_index; i < file_meta->request_count - 1; i++) {
        file_meta->pending_requests[i] = file_meta->pending_requests[i + 1];
    }
    file_meta->request_count--;
    
    send_success_response(client_fd, "Access request rejected");
    log_operation("NM", "INFO", NULL, 0, msg->username, "REJECT_REQUEST", msg->filename, "Success");
}