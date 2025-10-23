#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <filesystem>
#include <map>
#include <vector>
#include <set>
#include <cctype>
#include <algorithm>
#include "json.hpp"
using json = nlohmann::json;
using namespace std;
namespace fs = std::filesystem;

set<string> stop_words = {
    "the", "is", "am", "are", "and", "or", "in", "on", "a", "an", "of", "to", "it", "for", "by", "be", "this", "that", "was"
};

string to_lower(const string &word) {
    string result = word;
    transform(result.begin(), result.end(), result.begin(), ::tolower);
    return result;
}

vector<string> tokenize(const string &text) {
    vector<string> tokens;
    string token;
    for (char c : text) {
        if (isalnum(c))
            token += tolower(c);
        else {
            if (!token.empty()) {
                tokens.push_back(token);
                token.clear();
            }
        }
    }
    if (!token.empty())
        tokens.push_back(token);
    return tokens;
}

// files docId to filePath mapping
map<int, string> create_doc_mappings(const string &folderPath, const string &mappingFile) {
    map<int, string> doc_mapping;
    ofstream mappingOut(mappingFile);
    if (!mappingOut.is_open()) {
        cerr << "Error opening mapping file: " << mappingFile << endl;
        exit(1);
    }

    int docid = 1;
    for (const auto &entry : fs::directory_iterator(folderPath)) {
        if (entry.is_regular_file() && entry.path().extension() == ".txt") {
            string filePath = entry.path().string();
            doc_mapping[docid] = filePath;
            mappingOut << docid << "," << filePath << endl;
            cout << "Reading doc " << docid << ": " << filePath << endl;
            docid++;
        }
    }

    mappingOut.close();
    cout << " Document mapping completed. Saved to: " << mappingFile << endl;
    return doc_mapping;
}

// build positional inverted index
map<string, pair<int, map<int, vector<int>>>> build_positional_index(const map<int, string> &doc_mapping) {
    map<string, pair<int, map<int, vector<int>>>> index;

    for (auto &[docid, path] : doc_mapping) {
        ifstream file(path);
        if (!file.is_open()) {
            cerr << "Error opening " << path << endl;
            continue;
        }

        stringstream buffer;
        buffer << file.rdbuf();
        string content = buffer.str();
        vector<string> tokens = tokenize(content);

        // iterate over tokens and build index
        for (int pos = 0; pos < (int)tokens.size(); ++pos) {
            string term = tokens[pos];
            if (stop_words.count(term) || term.size() < 3)
                continue;

            auto &entry = index[term];
            entry.first++; // increment doc frequency

            entry.second[docid].push_back(pos);
        }
    }

    cout << " Positional inverted index built successfully.\n";
    return index;
}

// save index to JSON file
void save_index_to_json(const map<string, pair<int, map<int, vector<int>>>> &index, const string &output_file) {
    ofstream out(output_file);
    if (!out.is_open()) {
        cerr << "Error opening output file: " << output_file << endl;
        return;
    }

    for (auto &[term, data] : index) {
        int df = data.first;
        const auto &postings = data.second;

        json postings_list = json::array();
        for (auto &[doc, positions] : postings) {
            postings_list.push_back({{to_string(doc), positions}});
        }

        json term_entry;
        json term_data = json::array();
        term_data.push_back(df);
        for (auto &[doc, positions] : postings) {
            term_data.push_back({{to_string(doc), positions}});
        }
        term_entry[term] = term_data;
        out << term_entry.dump() << "\n";
    }

    out.close();
    cout << "✅ Positional index saved to: " << output_file << endl;
}

// load index back into memory
map<string, pair<int, map<int, vector<int>>>> load_positional_index(const string &file_path) {
    map<string, pair<int, map<int, vector<int>>>> index;
    ifstream file(file_path);
    if (!file.is_open()) {
        cerr << "Error opening index file: " << file_path << endl;
        return index;
    }

    string line;
    while (getline(file, line)) {
        json entry = json::parse(line);
        for (auto &[term, data] : entry.items()) {
            int df = data[0];
            map<int, vector<int>> postings;

            for (size_t i = 1; i < data.size(); ++i) {
                for (auto &[doc, positions] : data[i].items()) {
                    postings[stoi(doc)] = positions.get<vector<int>>();
                }
            }

            index[term] = {df, postings};
        }
    }

    return index;
}

// --- perform phrase query
vector<int> phrase_query(const string &query, const map<string, pair<int, map<int, vector<int>>>> &index) {
    vector<string> terms = tokenize(query);
    if (terms.empty()) return {};

    // if any term missing there wont be no result
    for (const auto &term : terms) {
        if (!index.count(term)) return {};
    }

    set<int> result_docs;
    for (auto &[doc, _] : index.at(terms[0]).second)
        result_docs.insert(doc);

    // intersection of all docs containing all terms
    for (size_t i = 1; i < terms.size(); ++i) {
        set<int> current_docs;
        for (auto &[doc, _] : index.at(terms[i]).second)
            current_docs.insert(doc);

        set<int> temp;
        set_intersection(result_docs.begin(), result_docs.end(),
                         current_docs.begin(), current_docs.end(),
                         inserter(temp, temp.begin()));
        result_docs = temp;
    }

    // check for positional adjacency
    vector<int> final_docs;
    for (int doc : result_docs) {
        bool match = false;
        const auto &first_positions = index.at(terms[0]).second.at(doc);
        vector<vector<int>> positions_list;
        for (const auto &term : terms)
            positions_list.push_back(index.at(term).second.at(doc));

        for (int pos : first_positions) {
            bool ok = true;
            for (size_t i = 1; i < positions_list.size(); ++i) {
                if (find(positions_list[i].begin(), positions_list[i].end(), pos + (int)i) == positions_list[i].end()) {
                    ok = false;
                    break;
                }
            }
            if (ok) {
                match = true;
                break;
            }
        }
        if (match)
            final_docs.push_back(doc);
    }

    return final_docs;
}

int main() {
    string folderPath = "../data";
    string mappingFile = "../output/docId_filePath_mapping.csv";
    string indexFile = "../output/pos_inverted_index.json";

    // Step 1: build doc mappings
    auto doc_mapping = create_doc_mappings(folderPath, mappingFile);

    // Step 2: build positional inverted index
    auto index = build_positional_index(doc_mapping);

    // Step 3: save to JSON
    save_index_to_json(index, indexFile);

    // Step 4: load index again
    auto loaded_index = load_positional_index(indexFile);

    // Step 5: handle user queries
    string query;
    while (true) {
        cout << "\nEnter a phrase query (or 'exit' to quit): ";
        getline(cin, query);
        if (to_lower(query) == "exit")
            break;

        vector<int> results = phrase_query(query, loaded_index);
        if (results.empty()) {
            cout << "No documents match your query.\n";
        } else {
            cout << "Matching documents:\n";
            for (int doc : results) {
                cout << "  - " << doc_mapping[doc] << endl;
            }
        }
    }

    return 0;
}
