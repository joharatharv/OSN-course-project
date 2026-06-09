#include "common.h"
#include <ctype.h>
#include <netinet/tcp.h>

// Create a socket and bind to specified IP and port
int create_socket(const char* bind_ip, int port) {
    int socket_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (socket_fd < 0) {
        perror("Socket creation failed");
        return -1;
    }

    // Set socket options to reuse address
    int opt = 1;
    if (setsockopt(socket_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        perror("Setsockopt failed");
        close(socket_fd);
        return -1;
    }

    struct sockaddr_in server_addr;
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    
    // Bind to specific IP or all interfaces
    if (strcmp(bind_ip, "0.0.0.0") == 0) {
        server_addr.sin_addr.s_addr = INADDR_ANY;
    } else {
        if (inet_pton(AF_INET, bind_ip, &server_addr.sin_addr) <= 0) {
            perror("Invalid bind IP address");
            close(socket_fd);
            return -1;
        }
    }
    
    server_addr.sin_port = htons(port);

    if (bind(socket_fd, (struct sockaddr*)&server_addr, sizeof(server_addr)) < 0) {
        perror("Bind failed");
        close(socket_fd);
        return -1;
    }

    if (listen(socket_fd, MAX_CLIENTS) < 0) {
        perror("Listen failed");
        close(socket_fd);
        return -1;
    }

    return socket_fd;
}

// Connect to a server
int connect_to_server(const char* ip, int port) {
    int socket_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (socket_fd < 0) {
        perror("Socket creation failed");
        return -1;
    }

    struct sockaddr_in server_addr;
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(port);
    
    if (inet_pton(AF_INET, ip, &server_addr.sin_addr) <= 0) {
        perror("Invalid address");
        close(socket_fd);
        return -1;
    }

    if (connect(socket_fd, (struct sockaddr*)&server_addr, sizeof(server_addr)) < 0) {
        perror("Connection failed");
        close(socket_fd);
        return -1;
    }

    return socket_fd;
}

// Send a message over socket
void send_message(int socket_fd, network_message_t* msg) {
    // Force immediate transmission (disable Nagle's algorithm)
    int flag = 1;
    setsockopt(socket_fd, IPPROTO_TCP, TCP_NODELAY, &flag, sizeof(flag));
    
    ssize_t total_sent = 0;
    ssize_t bytes_to_send = sizeof(network_message_t);
    char* data = (char*)msg;
    
    // Ensure complete message is sent
    while (total_sent < bytes_to_send) {
        ssize_t bytes_sent = send(socket_fd, data + total_sent, bytes_to_send - total_sent, 0);
        if (bytes_sent < 0) {
            perror("Send failed");
            return;
        }
        total_sent += bytes_sent;
    }
    
    // Force flush the socket buffer
    fsync(socket_fd);
}

// Receive a message from socket
int receive_message(int socket_fd, network_message_t* msg) {
    ssize_t total_received = 0;
    ssize_t bytes_to_receive = sizeof(network_message_t);
    char* data = (char*)msg;
    
    // Clear the message structure first
    memset(msg, 0, sizeof(network_message_t));
    
    // Set socket timeout to prevent hanging - increased to handle message floods
    struct timeval timeout;
    timeout.tv_sec = 30;  // 30 second timeout (increased from 10)
    timeout.tv_usec = 0;
    setsockopt(socket_fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    
    // Ensure complete message is received
    while (total_received < bytes_to_receive) {
        ssize_t bytes_received = recv(socket_fd, data + total_received, bytes_to_receive - total_received, 0);
        if (bytes_received <= 0) {
            if (bytes_received == 0) {
                printf("Connection closed by peer\n");
            } else {
                perror("Receive failed");
            }
            return -1;
        }
        total_received += bytes_received;
    }
    
    return 0;
}

// Get current timestamp as string
char* get_timestamp() {
    char* timestamp = malloc(32);
    if (!timestamp) return NULL;
    
    time_t now = time(NULL);
    struct tm* tm_info = localtime(&now);
    strftime(timestamp, 32, "%Y-%m-%d %H:%M:%S", tm_info);
    return timestamp;
}

// Log message to file and console
void log_message(const char* component, const char* level, const char* message) {
    char log_filename[256];
    snprintf(log_filename, sizeof(log_filename), "logs/%s.log", component);
    
    char* timestamp = get_timestamp();
    
    FILE* log_file = fopen(log_filename, "a");
    if (log_file) {
        fprintf(log_file, "[%s] [%s] %s\n", timestamp ? timestamp : "N/A", level, message);
        fclose(log_file);
    }
    
    // Also print to console
    printf("[%s] [%s] [%s] %s\n", timestamp ? timestamp : "N/A", component, level, message);
    
    if (timestamp) free(timestamp);
}

// Validate filename
error_code_t validate_filename(const char* filename) {
    if (!filename || strlen(filename) == 0) {
        return ERROR_INVALID_OPERATION;
    }
    
    if (strlen(filename) >= MAX_FILENAME_LEN) {
        return ERROR_INVALID_OPERATION;
    }
    
    // Check for invalid characters
    const char* invalid_chars = "/\\:*?\"<>|";
    for (int i = 0; invalid_chars[i]; i++) {
        if (strchr(filename, invalid_chars[i])) {
            return ERROR_INVALID_OPERATION;
        }
    }
    
    return SUCCESS;
}

// Validate username
error_code_t validate_username(const char* username) {
    if (!username || strlen(username) == 0) {
        return ERROR_INVALID_USER;
    }
    
    if (strlen(username) >= MAX_USERNAME_LEN) {
        return ERROR_INVALID_USER;
    }
    
    // Check for invalid characters
    for (int i = 0; username[i]; i++) {
        if (!isalnum(username[i]) && username[i] != '_' && username[i] != '-') {
            return ERROR_INVALID_USER;
        }
    }
    
    return SUCCESS;
}

// Parse text into sentences
int parse_sentence(const char* text, char sentences[][MAX_SENTENCE_LEN]) {
    if (!text) return 0;
    
    int sentence_count = 0;
    int sentence_pos = 0;
    int text_len = strlen(text);
    
    for (int i = 0; i < text_len && sentence_count < 1000; i++) {
        char c = text[i];
        
        if (sentence_pos < MAX_SENTENCE_LEN - 1) {
            sentences[sentence_count][sentence_pos++] = c;
        }
        
        // Check for sentence delimiters
        if (c == '.' || c == '!' || c == '?') {
            sentences[sentence_count][sentence_pos] = '\0';
            sentence_count++;
            sentence_pos = 0;
        }
    }
    
    // If there's remaining text without delimiter, treat as incomplete sentence
    if (sentence_pos > 0 && sentence_count < 1000) {
        sentences[sentence_count][sentence_pos] = '\0';
        sentence_count++;
    }
    
    return sentence_count;
}

// Count words in a sentence
int count_words_in_sentence(const char* sentence) {
    if (!sentence) return 0;
    
    int word_count = 0;
    int in_word = 0;
    
    for (int i = 0; sentence[i]; i++) {
        if (sentence[i] != ' ' && sentence[i] != '\t' && sentence[i] != '\n') {
            if (!in_word) {
                word_count++;
                in_word = 1;
            }
        } else {
            in_word = 0;
        }
    }
    
    return word_count;
}

// Cleanup resources
void cleanup_resources() {
    printf("Cleanup completed\n");
}