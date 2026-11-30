CXX = g++
CXXFLAGS = -std=c++17 -O2 -Wall -Wextra
TARGET = spinning_bahar
SRC = Spinning-Bahar.cpp

all: $(TARGET)

$(TARGET): $(SRC)
	$(CXX) $(CXXFLAGS) $(SRC) -o $(TARGET)

run:$(TARGET)
	./$(TARGET)

clean:
	rm -f $(TARGET)
