#ifndef COMMON_H
#define COMMON_H

#define _GNU_SOURCE  // Enable GNU extensions including DT_REG and usleep
#define _DEFAULT_SOURCE  // Enable additional POSIX features

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <pthread.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <dirent.h>
#include <signal.h>
#include <ctype.h>

// Forward declarations
typedef struct TrieNode TrieNode;

// Constants
#define MAX_FILENAME_LEN 256
#define MAX_USERNAME_LEN 64
#define MAX_PATH_LEN 512
#define MAX_BUFFER_SIZE 4096
#define MAX_WORD_LEN 256
#define MAX_SENTENCE_LEN 2048
#define MAX_CLIENTS 100
#define MAX_STORAGE_SERVERS 50
#define MAX_FILES_PER_SERVER 1000
#define MAX_USERS 1000
#define STREAM_DELAY_MS 100
#define MAX_FOLDERNAME_LEN 256
#define MAX_FOLDERS 1000
#define MAX_FOLDER_DEPTH 10

// Ports
#define NM_PORT 8080
#define DEFAULT_SS_NM_PORT 8081
#define DEFAULT_SS_CLIENT_PORT 8082
#define DEFAULT_CLIENT_PORT 8083

// Error codes
typedef enum {
    SUCCESS = 0,
    ERROR_FILE_NOT_FOUND = 1,
    ERROR_PERMISSION_DENIED = 2,
    ERROR_FILE_LOCKED = 3,
    ERROR_INVALID_OPERATION = 4,
    ERROR_SERVER_UNAVAILABLE = 5,
    ERROR_NETWORK_ERROR = 6,
    ERROR_FILE_EXISTS = 7,
    ERROR_INVALID_USER = 8,
    ERROR_STORAGE_FULL = 9,
    ERROR_SENTENCE_OUT_OF_BOUNDS = 10
} error_code_t;

// Access types
typedef enum {
    ACCESS_NONE = 0,
    ACCESS_READ = 1,
    ACCESS_WRITE = 2,
    ACCESS_READ_WRITE = 3
} access_type_t;

// Message types
typedef enum {
    MSG_REGISTER_SS = 1,
    MSG_REGISTER_CLIENT = 2,
    MSG_CREATE_FILE = 3,
    MSG_DELETE_FILE = 4,
    MSG_READ_FILE = 5,
    MSG_WRITE_FILE = 6,
    MSG_VIEW_FILES = 7,
    MSG_INFO_FILE = 8,
    MSG_STREAM_FILE = 9,
    MSG_EXEC_FILE = 10,
    MSG_ADD_ACCESS = 11,
    MSG_REM_ACCESS = 12,
    MSG_LIST_USERS = 13,
    MSG_UNDO = 14,
    MSG_RESPONSE = 15,
    MSG_ERROR = 16,
    MSG_ACK = 17,
    MSG_HEARTBEAT = 18,
    MSG_DISCONNECT = 19,
    MSG_LOCK_SENTENCE = 20,
    MSG_UNLOCK_SENTENCE = 21,
    MSG_UPDATE_METADATA = 22,
    MSG_REGISTER_FILE = 23,
    // Bonus: Access Requests
    MSG_REQUEST_ACCESS = 24,
    MSG_VIEW_REQUESTS = 25,
    MSG_APPROVE_REQUEST = 26,
    MSG_REJECT_REQUEST = 27
} message_type_t;

// File access entry
typedef struct {
    char username[MAX_USERNAME_LEN];
    access_type_t access;
} file_access_t;

// Access request entry (BONUS)
typedef struct {
    char filename[MAX_FILENAME_LEN];
    char requester[MAX_USERNAME_LEN];
    access_type_t requested_access;
    time_t request_time;
} access_request_t;

// File metadata
typedef struct {
    char filename[MAX_FILENAME_LEN];
    char full_path[MAX_PATH_LEN];  // Full path including folders (e.g., "folder1/subfolder2/file.txt")
    char folder_path[MAX_PATH_LEN];  // Path to containing folder (e.g., "folder1/subfolder2")
    char owner[MAX_USERNAME_LEN];
    int word_count;
    int char_count;
    int sentence_count;
    time_t created_time;
    time_t last_accessed;
    time_t last_modified;
    file_access_t access_list[MAX_USERS];
    int access_count;
    access_request_t pending_requests[MAX_USERS];  // BONUS: Access requests
    int request_count;
    int ss_id;  // Storage server ID
    pthread_mutex_t file_mutex;
    int locked_sentences[1000];  // Bitmap for locked sentences
} file_metadata_t;

// Storage server info
typedef struct {
    int id;
    char ip[16];
    int nm_port;
    int client_port;
    int is_online;
    time_t last_heartbeat;
    char file_list[MAX_FILES_PER_SERVER][MAX_FILENAME_LEN];
    int file_count;
    pthread_mutex_t ss_mutex;
} storage_server_t;

// Client info
typedef struct {
    int id;
    char username[MAX_USERNAME_LEN];
    char ip[16];
    int port;
    int socket_fd;
    int is_connected;
    time_t connect_time;
} client_info_t;

// Network message structure
typedef struct {
    message_type_t type;
    int client_id;
    int ss_id;
    error_code_t error_code;
    char filename[MAX_FILENAME_LEN];
    char foldername[MAX_FOLDERNAME_LEN];
    char folder_path[MAX_PATH_LEN];  // For specifying folder paths
    char username[MAX_USERNAME_LEN];
    char data[MAX_BUFFER_SIZE];
    int data_len;
    int sentence_num;
    int word_index;
    access_type_t access_type;
    char flags[16];  // For command flags like -a, -l
    int request_id;  // BONUS: For access request approval/rejection
    char tag[64];    // BONUS: For checkpoints
} network_message_t;

// Write operation structure
typedef struct {
    char filename[MAX_FILENAME_LEN];
    int sentence_num;
    int word_index;
    char content[MAX_WORD_LEN];
    char username[MAX_USERNAME_LEN];
    time_t timestamp;
} write_operation_t;

// Function prototypes
int create_socket(const char* bind_ip, int port);
int connect_to_server(const char* ip, int port);
void send_message(int socket_fd, network_message_t* msg);
int receive_message(int socket_fd, network_message_t* msg);
void log_message(const char* component, const char* level, const char* message);
char* get_timestamp();
error_code_t validate_filename(const char* filename);
error_code_t validate_foldername(const char* foldername);
error_code_t validate_username(const char* username);
int parse_sentence(const char* text, char sentences[][MAX_SENTENCE_LEN]);
int count_words_in_sentence(const char* sentence);
char* normalize_path(const char* path);
int is_valid_path(const char* path);
void cleanup_resources();

// Trie helper functions
void trie_collect_words(TrieNode* node, char* current_word, int index, char results[][MAX_FILENAME_LEN], int* count, int max_results);
int has_access_to_file(file_metadata_t* metadata, const char* username, access_type_t required_access);

#endif // COMMON_H