CXX := c++
CXXFLAGS := -std=c++17 -Wall -Wextra -pedantic -pthread
TARGET := search_engine

.PHONY: all clean

all: $(TARGET)

$(TARGET): main.cpp
	$(CXX) $(CXXFLAGS) main.cpp -o $(TARGET)

clean:
	rm -f $(TARGET)
