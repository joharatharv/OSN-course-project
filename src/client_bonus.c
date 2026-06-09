// BONUS FEATURE IMPLEMENTATIONS FOR CLIENT

// Add these functions to client.c at the end

// BONUS: Request Access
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

// BONUS: View Pending Requests (Owner)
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

// BONUS: Approve Access Request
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

// BONUS: Reject Access Request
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
