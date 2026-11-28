// wkbre2 - WK Engine Reimplementation
// (C) 2021 AdrienTD
// Licensed under the GNU General Public License 3

#include "GSFileParser.h"
#include <cstdlib>

static bool isnewline(char c) { return (c == '\n') || (c == '\r'); }
static bool iswhitespace(char c) { return isspace((unsigned char)c); }

// Move the cursor to the beginning of the next line.
void GSFileParser::advanceLine() {
	auto& c = cursor;

	while (!endReached() && !isnewline(*c)) c++;

	if (endReached())
		eof = true;
	else if (c[0] == '\r' && c + 1 < textEnd && c[1] == '\n')
		c += 2;
	else
		c++;

	eol = false;
	++linenum;
}

// Return the next word as a string.
std::string GSFileParser::nextString(bool quoted) {
	auto& c = cursor;

	// Find beginning of next word
	while (!endReached() && !isnewline(*c) && iswhitespace(*c)) c++; // 0 is not a space
	if (quoted) {
		if (!endReached() && *c == '\"')
			c++;
		else
			quoted = false;
	}
	const char *beg = c;

	// Find end of word
	const char *end;
	if (quoted) {
		while (!endReached() && !isnewline(*c) && (*c != '\"')) c++;
		end = c;
		if (!endReached() && *c == '\"')
			c++;
	}
	else {
		while (!endReached() && !iswhitespace(*c)) c++;
		end = c;
	}

	// Skip the spaces after the word, to check if it is the last word in the line.
	while (!endReached() && !isnewline(*c) && iswhitespace(*c)) c++; // 0 is not a space

	eof = endReached();
	eol = eof || isnewline(*c);
	return std::string(beg, end - beg);
}

// Read an integer number.
int GSFileParser::nextInt() {
	return atoi(nextString().c_str());
}

// Read a floating-point number.
float GSFileParser::nextFloat() {
	return (float)atof(nextString().c_str());
}

std::string GSFileParser::nextTag()
{
	std::string tag = nextString();
	if (tag == "/*") {
		while (!eof) {
			if (endReached())
				return {};
			else if (cursor[0] == '*' && cursor + 1 < textEnd && cursor[1] == '/') {
				tag = nextString();
				break;
			}
			else if (isnewline(cursor[0]))
				advanceLine();
			else
				++cursor;
		}
	}
	return tag;
}

std::string GSFileParser::locate() const {
	return fileName + " (line " + std::to_string(linenum) + ')';
}

bool GSFileParser::endReached() const {
	return cursor >= textEnd;
}
