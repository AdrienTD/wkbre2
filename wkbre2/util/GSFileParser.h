// wkbre2 - WK Engine Reimplementation
// (C) 2021 AdrienTD
// Licensed under the GNU General Public License 3

#pragma once

#include <string>

struct GSFileParser
{
	const char* cursor;
	const char* textEnd;
	bool eof, eol;
	int linenum = 1;

	std::string fileName = "somewhere"; // used to indicate file locations in gameset errors
	int fileIndex = -1;

	// Move the cursor to the beginning of the next line.
	void advanceLine();

	// Read a string.
	// If quoted=true, and a quote character is present, the string starts from the first to the last quote; quotes excluded.
	// Otherwise, the string ends until the next whitespace.
	std::string nextString(bool quoted = false);

	// Read an integer number.
	int nextInt();

	// Read a floating-point number.
	float nextFloat();

	// Read a leading tag.
	// Should only be used when the cursor is at the beginning of the line.
	// Comments are processed: if a /* is encountered, the entire comment is skipped, and the tag next to it is returned.
	std::string nextTag();

	// Get a string indicating the position of the cursor.
	// Example: "Warrior Kings Game Set\Mechanic.cpp (line 99)"
	std::string locate() const;

	GSFileParser(const char *text, size_t length) : cursor(text), textEnd(text + length), eof(false), eol(false) {}

private:
	bool endReached() const;
};
