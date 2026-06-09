#include "trie.h"

// Create a new trie
Trie* create_trie() {
    Trie* trie = (Trie*)malloc(sizeof(Trie));
    if (!trie) return NULL;
    
    trie->root = create_node();
    if (!trie->root) {
        free(trie);
        return NULL;
    }
    
    trie->total_files = 0;
    pthread_mutex_init(&trie->trie_mutex, NULL);
    
    return trie;
}

// Create a new trie node
TrieNode* create_node() {
    TrieNode* node = (TrieNode*)malloc(sizeof(TrieNode));
    if (!node) return NULL;
    
    for (int i = 0; i < ALPHABET_SIZE; i++) {
        node->children[i] = NULL;
    }
    
    node->is_end_of_word = 0;
    node->file_metadata = NULL;
    node->parent = NULL;
    node->character = '\0';
    
    return node;
}

// Destroy a trie node and its children
void destroy_node(TrieNode* node) {
    if (!node) return;
    
    for (int i = 0; i < ALPHABET_SIZE; i++) {
        if (node->children[i]) {
            destroy_node(node->children[i]);
        }
    }
    
    free(node);
}

// Destroy the entire trie
void destroy_trie(Trie* trie) {
    if (!trie) return;
    
    destroy_node(trie->root);
    pthread_mutex_destroy(&trie->trie_mutex);
    free(trie);
}

// Insert a filename into the trie
int trie_insert(Trie* trie, const char* filename, file_metadata_t* metadata) {
    if (!trie || !filename || !metadata) return 0;
    
    pthread_mutex_lock(&trie->trie_mutex);
    
    TrieNode* current = trie->root;
    int len = strlen(filename);
    
    for (int i = 0; i < len; i++) {
        unsigned char index = (unsigned char)filename[i];
        
        if (!current->children[index]) {
            current->children[index] = create_node();
            if (!current->children[index]) {
                pthread_mutex_unlock(&trie->trie_mutex);
                return 0;
            }
            current->children[index]->parent = current;
            current->children[index]->character = filename[i];
        }
        
        current = current->children[index];
    }
    
    if (!current->is_end_of_word) {
        trie->total_files++;
    }
    
    current->is_end_of_word = 1;
    current->file_metadata = metadata;
    
    pthread_mutex_unlock(&trie->trie_mutex);
    return 1;
}

// Search for a filename in the trie
file_metadata_t* trie_search(Trie* trie, const char* filename) {
    if (!trie || !filename) return NULL;
    
    pthread_mutex_lock(&trie->trie_mutex);
    
    TrieNode* current = trie->root;
    int len = strlen(filename);
    
    for (int i = 0; i < len; i++) {
        unsigned char index = (unsigned char)filename[i];
        
        if (!current->children[index]) {
            pthread_mutex_unlock(&trie->trie_mutex);
            return NULL;
        }
        
        current = current->children[index];
    }
    
    file_metadata_t* result = NULL;
    if (current->is_end_of_word) {
        result = current->file_metadata;
    }
    
    pthread_mutex_unlock(&trie->trie_mutex);
    return result;
}

// Delete a filename from the trie
int trie_delete(Trie* trie, const char* filename) {
    if (!trie || !filename) return 0;
    
    pthread_mutex_lock(&trie->trie_mutex);
    
    TrieNode* current = trie->root;
    int len = strlen(filename);
    
    // First, find the node
    for (int i = 0; i < len; i++) {
        unsigned char index = (unsigned char)filename[i];
        
        if (!current->children[index]) {
            pthread_mutex_unlock(&trie->trie_mutex);
            return 0;  // Filename not found
        }
        
        current = current->children[index];
    }
    
    if (!current->is_end_of_word) {
        pthread_mutex_unlock(&trie->trie_mutex);
        return 0;  // Filename not found
    }
    
    // Mark as not end of word
    current->is_end_of_word = 0;
    current->file_metadata = NULL;
    trie->total_files--;
    
    // Clean up nodes if they have no children and are not end of other words
    while (current != trie->root && !current->is_end_of_word) {
        int has_children = 0;
        for (int i = 0; i < ALPHABET_SIZE; i++) {
            if (current->children[i]) {
                has_children = 1;
                break;
            }
        }
        
        if (has_children) break;
        
        TrieNode* parent = current->parent;
        if (parent) {
            unsigned char index = (unsigned char)current->character;
            parent->children[index] = NULL;
            free(current);
        }
        
        current = parent;
    }
    
    pthread_mutex_unlock(&trie->trie_mutex);
    return 1;
}

// Search for files with a given prefix
int trie_search_prefix(Trie* trie, const char* prefix, char results[][MAX_FILENAME_LEN], int max_results) {
    if (!trie || !prefix || !results) return 0;
    
    pthread_mutex_lock(&trie->trie_mutex);
    
    TrieNode* current = trie->root;
    int prefix_len = strlen(prefix);
    
    // Navigate to the prefix
    for (int i = 0; i < prefix_len; i++) {
        unsigned char index = (unsigned char)prefix[i];
        
        if (!current->children[index]) {
            pthread_mutex_unlock(&trie->trie_mutex);
            return 0;  // Prefix not found
        }
        
        current = current->children[index];
    }
    
    // Collect all words starting from this node
    char current_word[MAX_FILENAME_LEN];
    strcpy(current_word, prefix);
    int count = 0;
    
    trie_collect_words(current, current_word, prefix_len, results, &count, max_results);
    
    pthread_mutex_unlock(&trie->trie_mutex);
    return count;
}

// Get all files in the trie
int trie_get_all_files(Trie* trie, char results[][MAX_FILENAME_LEN], int max_results) {
    if (!trie || !results) return 0;
    
    pthread_mutex_lock(&trie->trie_mutex);
    
    char current_word[MAX_FILENAME_LEN];
    current_word[0] = '\0';
    int count = 0;
    
    trie_collect_words(trie->root, current_word, 0, results, &count, max_results);
    
    pthread_mutex_unlock(&trie->trie_mutex);
    return count;
}

// Get files that a user has access to
void trie_get_files_with_access(Trie* trie, const char* username, char results[][MAX_FILENAME_LEN], int max_results, int* count) {
    if (!trie || !username || !results || !count) return;
    
    *count = 0;
    char all_files[MAX_FILES_PER_SERVER][MAX_FILENAME_LEN];
    int total_files = trie_get_all_files(trie, all_files, MAX_FILES_PER_SERVER);
    
    for (int i = 0; i < total_files && *count < max_results; i++) {
        file_metadata_t* metadata = trie_search(trie, all_files[i]);
        if (metadata && has_access_to_file(metadata, username, ACCESS_READ)) {
            strcpy(results[*count], all_files[i]);
            (*count)++;
        }
    }
}

// Helper function to collect words from trie
void trie_collect_words(TrieNode* node, char* current_word, int index, char results[][MAX_FILENAME_LEN], int* count, int max_results) {
    if (!node || *count >= max_results) return;
    
    if (node->is_end_of_word) {
        current_word[index] = '\0';
        strcpy(results[*count], current_word);
        (*count)++;
    }
    
    for (int i = 0; i < ALPHABET_SIZE && *count < max_results; i++) {
        if (node->children[i]) {
            current_word[index] = (char)i;
            trie_collect_words(node->children[i], current_word, index + 1, results, count, max_results);
        }
    }
}

// Check if user has access to file
int has_access_to_file(file_metadata_t* metadata, const char* username, access_type_t required_access) {
    if (!metadata || !username) return 0;
    
    // Owner always has full access
    if (strcmp(metadata->owner, username) == 0) {
        return 1;
    }
    
    // Check access list
    for (int i = 0; i < metadata->access_count; i++) {
        if (strcmp(metadata->access_list[i].username, username) == 0) {
            access_type_t user_access = metadata->access_list[i].access;
            
            if (required_access == ACCESS_READ) {
                return (user_access == ACCESS_READ || user_access == ACCESS_READ_WRITE);
            } else if (required_access == ACCESS_WRITE) {
                return (user_access == ACCESS_READ_WRITE);
            }
        }
    }
    
    return 0;
}