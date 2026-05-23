#include <algorithm>
#include <cctype>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

using Posting = std::pair<std::string, int>;
using InvertedIndex = std::unordered_map<std::string, std::vector<Posting>>;

class SearchEngine {
public:
    bool buildIndex(const std::string& folderPath) {
        clear();

        fs::path root(folderPath);
        if (!fs::exists(root)) {
            lastError_ = "Folder not found: " + folderPath;
            return false;
        }

        if (!fs::is_directory(root)) {
            lastError_ = "Path is not a folder: " + folderPath;
            return false;
        }

        // Walk the directory tree and collect every .txt file before starting worker threads.
        try {
            for (const auto& entry : fs::recursive_directory_iterator(root)) {
                if (entry.is_regular_file() && toLower(entry.path().extension().string()) == ".txt") {
                    textFiles_.push_back(entry.path());
                }
            }
        } catch (const fs::filesystem_error& error) {
            lastError_ = std::string("Failed to scan folder: ") + error.what();
            return false;
        }

        if (textFiles_.empty()) {
            lastError_ = "No .txt files found in the selected folder.";
            return false;
        }

        // Use a bounded number of threads so small folders do not create unnecessary workers.
        unsigned int hardwareThreads = std::thread::hardware_concurrency();
        std::size_t workerCount = hardwareThreads == 0 ? 2 : hardwareThreads;
        workerCount = std::min(workerCount, textFiles_.size());

        std::vector<std::thread> workers;
        workers.reserve(workerCount);

        // Split the file list into contiguous chunks and index each chunk on a separate thread.
        std::size_t chunkSize = (textFiles_.size() + workerCount - 1) / workerCount;
        for (std::size_t worker = 0; worker < workerCount; ++worker) {
            std::size_t begin = worker * chunkSize;
            std::size_t end = std::min(begin + chunkSize, textFiles_.size());
            if (begin >= end) {
                break;
            }

            workers.emplace_back(&SearchEngine::indexFileRange, this, begin, end);
        }

        for (std::thread& worker : workers) {
            worker.join();
        }

        return true;
    }

    std::vector<Posting> search(const std::string& keyword) const {
        std::string normalizedKeyword = normalizeToken(keyword);
        if (normalizedKeyword.empty()) {
            return {};
        }

        auto found = index_.find(normalizedKeyword);
        if (found == index_.end()) {
            return {};
        }

        std::vector<Posting> results = found->second;

        // Rank matches by descending frequency, then by filename for deterministic output.
        std::sort(results.begin(), results.end(), [](const Posting& left, const Posting& right) {
            if (left.second != right.second) {
                return left.second > right.second;
            }
            return left.first < right.first;
        });

        return results;
    }

    void printStats() const {
        std::cout << "\nIndexed files: " << textFiles_.size() << '\n';
        std::cout << "Unique keywords: " << index_.size() << "\n\n";
    }

    const std::string& lastError() const {
        return lastError_;
    }

    bool hasIndex() const {
        return !index_.empty();
    }

private:
    InvertedIndex index_;
    std::vector<fs::path> textFiles_;
    std::mutex indexMutex_;
    std::mutex errorMutex_;
    std::string lastError_;

    void clear() {
        std::lock_guard<std::mutex> lock(indexMutex_);
        index_.clear();
        textFiles_.clear();
        lastError_.clear();
    }

    static std::string toLower(const std::string& text) {
        std::string lowered;
        lowered.reserve(text.size());
        for (unsigned char character : text) {
            lowered.push_back(static_cast<char>(std::tolower(character)));
        }
        return lowered;
    }

    static std::string normalizeToken(const std::string& rawToken) {
        std::string normalized;

        // Keep only alphanumeric characters so punctuation does not affect keyword matching.
        for (unsigned char character : rawToken) {
            if (std::isalnum(character)) {
                normalized.push_back(static_cast<char>(std::tolower(character)));
            }
        }

        return normalized;
    }

    static std::unordered_map<std::string, int> countWordsInFile(const fs::path& filePath) {
        std::ifstream input(filePath);
        std::unordered_map<std::string, int> wordCounts;

        if (!input) {
            return wordCounts;
        }

        // Read whitespace-separated tokens and normalize them for case-insensitive indexing.
        std::string token;
        while (input >> token) {
            std::string normalized = normalizeToken(token);
            if (!normalized.empty()) {
                ++wordCounts[normalized];
            }
        }

        return wordCounts;
    }

    void indexFileRange(std::size_t begin, std::size_t end) {
        for (std::size_t index = begin; index < end; ++index) {
            const fs::path& filePath = textFiles_[index];
            std::unordered_map<std::string, int> fileWordCounts = countWordsInFile(filePath);

            if (fileWordCounts.empty()) {
                continue;
            }

            // Merge this file's counts into the shared inverted index under a mutex.
            std::lock_guard<std::mutex> lock(indexMutex_);
            for (const auto& wordCount : fileWordCounts) {
                index_[wordCount.first].push_back({filePath.string(), wordCount.second});
            }
        }
    }
};

void printMenu() {
    std::cout << "===== C++ Text Search Engine =====\n";
    std::cout << "1. Build index from folder\n";
    std::cout << "2. Search keyword\n";
    std::cout << "3. Show index statistics\n";
    std::cout << "4. Exit\n";
    std::cout << "Choose an option: ";
}

int readChoice() {
    int choice = 0;
    if (!(std::cin >> choice)) {
        std::cin.clear();
        std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
        return -1;
    }

    std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
    return choice;
}

void handleBuildIndex(SearchEngine& engine) {
    std::cout << "Enter folder path: ";
    std::string folderPath;
    std::getline(std::cin, folderPath);

    if (folderPath.empty()) {
        std::cout << "Folder path cannot be empty.\n\n";
        return;
    }

    std::cout << "Indexing .txt files recursively...\n";
    if (!engine.buildIndex(folderPath)) {
        std::cout << "Error: " << engine.lastError() << "\n\n";
        return;
    }

    std::cout << "Index built successfully.\n";
    engine.printStats();
}

void handleSearch(const SearchEngine& engine) {
    if (!engine.hasIndex()) {
        std::cout << "No index is available. Build an index first.\n\n";
        return;
    }

    std::cout << "Enter keyword: ";
    std::string keyword;
    std::getline(std::cin, keyword);

    std::vector<Posting> results = engine.search(keyword);
    if (results.empty()) {
        std::cout << "No matches found for \"" << keyword << "\".\n\n";
        return;
    }

    // Display ranked search results with the highest-frequency files first.
    std::cout << "\nResults for \"" << keyword << "\":\n";
    for (std::size_t rank = 0; rank < results.size(); ++rank) {
        std::cout << rank + 1 << ". " << results[rank].first
                  << " - frequency: " << results[rank].second << '\n';
    }
    std::cout << '\n';
}

int main() {
    SearchEngine engine;

    // Main menu loop keeps the program interactive until the user exits.
    while (true) {
        printMenu();
        int choice = readChoice();

        switch (choice) {
            case 1:
                handleBuildIndex(engine);
                break;
            case 2:
                handleSearch(engine);
                break;
            case 3:
                engine.printStats();
                break;
            case 4:
                std::cout << "Goodbye.\n";
                return 0;
            default:
                std::cout << "Invalid option. Please choose 1, 2, 3, or 4.\n\n";
                break;
        }
    }
}
