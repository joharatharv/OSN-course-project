#ifndef TRIE_H
#define TRIE_H

#include "common.h"

#define ALPHABET_SIZE 256  // Support all ASCII characters

// Trie node structure
typedef struct TrieNode {
    struct TrieNode* children[ALPHABET_SIZE];
    int is_end_of_word;
    file_metadata_t* file_metadata;  // Pointer to file metadata if this is end of filename
    struct TrieNode* parent;
    char character;
} TrieNode;

// Trie structure
typedef struct {
    TrieNode* root;
    int total_files;
    pthread_mutex_t trie_mutex;
} Trie;

// Function prototypes
Trie* create_trie();
void destroy_trie(Trie* trie);
TrieNode* create_node();
void destroy_node(TrieNode* node);

int trie_insert(Trie* trie, const char* filename, file_metadata_t* metadata);
file_metadata_t* trie_search(Trie* trie, const char* filename);
int trie_delete(Trie* trie, const char* filename);

// Search functions
int trie_search_prefix(Trie* trie, const char* prefix, char results[][MAX_FILENAME_LEN], int max_results);
int trie_get_all_files(Trie* trie, char results[][MAX_FILENAME_LEN], int max_results);
void trie_get_files_with_access(Trie* trie, const char* username, char results[][MAX_FILENAME_LEN], int max_results, int* count);

// Helper functions
void trie_collect_words(TrieNode* node, char* current_word, int index, char results[][MAX_FILENAME_LEN], int* count, int max_results);
int has_access_to_file(file_metadata_t* metadata, const char* username, access_type_t required_access);

#endif // TRIE_H