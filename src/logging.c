#include "common.h"

// Initialize logging system
int init_logging() {
    // Create logs directory if it doesn't exist
    struct stat st = {0};
    if (stat("logs", &st) == -1) {
        mkdir("logs", 0755);
    }
    return 0;
}

// Close logging system
void close_logging() {
    // Nothing to close in simplified version
}

// Enhanced logging function with more details
void log_operation(const char* component, const char* level, const char* client_ip, 
                  int client_port, const char* username, const char* operation, 
                  const char* filename, const char* result) {
    
    char timestamp[32];
    time_t now = time(NULL);
    struct tm* tm_info = localtime(&now);
    strftime(timestamp, sizeof(timestamp), "%Y-%m-%d %H:%M:%S", tm_info);
    
    // Create detailed log entry
    char log_entry[1024];
    snprintf(log_entry, sizeof(log_entry), 
             "[%s] [%s] [%s] Client: %s:%d | User: %s | Op: %s | File: %s | Result: %s",
             timestamp, component, level, 
             client_ip ? client_ip : "N/A", 
             client_port,
             username ? username : "N/A",
             operation ? operation : "N/A",
             filename ? filename : "N/A",
             result ? result : "N/A");
    
    // Log to component-specific file
    char log_filename[256];
    snprintf(log_filename, sizeof(log_filename), "logs/%s.log", component);
    
    FILE* component_log = fopen(log_filename, "a");
    if (component_log) {
        fprintf(component_log, "%s\n", log_entry);
        fclose(component_log);
    }
    
    // Log to global system log
    FILE* global_log = fopen("logs/system.log", "a");
    if (global_log) {
        fprintf(global_log, "%s\n", log_entry);
        fclose(global_log);
    }
    
    // Print to console for immediate feedback
    printf("%s\n", log_entry);
}

// Log network messages
void log_network_message(const char* component, const char* direction, 
                        network_message_t* msg, const char* peer_info) {
    if (!msg) return;
    
    char message_type[64];
    switch (msg->type) {
        case MSG_REGISTER_SS: strcpy(message_type, "REGISTER_SS"); break;
        case MSG_REGISTER_CLIENT: strcpy(message_type, "REGISTER_CLIENT"); break;
        case MSG_CREATE_FILE: strcpy(message_type, "CREATE_FILE"); break;
        case MSG_DELETE_FILE: strcpy(message_type, "DELETE_FILE"); break;
        case MSG_READ_FILE: strcpy(message_type, "READ_FILE"); break;
        case MSG_WRITE_FILE: strcpy(message_type, "WRITE_FILE"); break;
        case MSG_VIEW_FILES: strcpy(message_type, "VIEW_FILES"); break;
        case MSG_INFO_FILE: strcpy(message_type, "INFO_FILE"); break;
        case MSG_STREAM_FILE: strcpy(message_type, "STREAM_FILE"); break;
        case MSG_EXEC_FILE: strcpy(message_type, "EXEC_FILE"); break;
        case MSG_ADD_ACCESS: strcpy(message_type, "ADD_ACCESS"); break;
        case MSG_REM_ACCESS: strcpy(message_type, "REM_ACCESS"); break;
        case MSG_LIST_USERS: strcpy(message_type, "LIST_USERS"); break;
        case MSG_UNDO: strcpy(message_type, "UNDO"); break;
        case MSG_RESPONSE: strcpy(message_type, "RESPONSE"); break;
        case MSG_ERROR: strcpy(message_type, "ERROR"); break;
        case MSG_ACK: strcpy(message_type, "ACK"); break;
        case MSG_HEARTBEAT: strcpy(message_type, "HEARTBEAT"); break;
        case MSG_DISCONNECT: strcpy(message_type, "DISCONNECT"); break;
        case MSG_UPDATE_METADATA: strcpy(message_type, "UPDATE_METADATA"); break;
        case MSG_REGISTER_FILE: strcpy(message_type, "REGISTER_FILE"); break;
        default: strcpy(message_type, "UNKNOWN"); break;
    }
    
    char log_entry[512];
    snprintf(log_entry, sizeof(log_entry),
             "Network %s: %s | Peer: %s | User: %s | File: %s | Error: %d",
             direction, message_type, 
             peer_info ? peer_info : "N/A",
             msg->username[0] ? msg->username : "N/A",
             msg->filename[0] ? msg->filename : "N/A",
             msg->error_code);
    
    log_operation(component, "NET", NULL, 0, msg->username, message_type, msg->filename, log_entry);
}

// Log system events
void log_system_event(const char* component, const char* event_type, const char* details) {
    log_operation(component, "SYS", NULL, 0, NULL, event_type, NULL, details);
}

// Log errors with stack trace information
void log_error(const char* component, const char* function, int line, 
              const char* error_msg, int error_code) {
    char detailed_error[512];
    snprintf(detailed_error, sizeof(detailed_error),
             "Error in %s:%d - %s (Code: %d)", 
             function, line, error_msg, error_code);
    
    log_operation(component, "ERROR", NULL, 0, NULL, "ERROR", NULL, detailed_error);
}

// Set logging level
void set_logging_enabled(int enabled) {
    (void)enabled; // Simplified - always enabled
}

// Flush all log buffers
void flush_logs() {
    // Nothing to flush in simplified version
}