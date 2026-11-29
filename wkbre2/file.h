// wkbre2 - WK Engine Reimplementation
// (C) 2021 AdrienTD
// Licensed under the GNU General Public License 3

#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <type_traits>
#include <variant>
#include <vector>

struct DataOwner
{
	std::unique_ptr<uint8_t[]> m_data;
	size_t m_length = 0;

	const uint8_t* data() const {return m_data.get();}
	size_t size() const {return m_length;}
};

struct DataPointer
{
	const uint8_t* m_ptr = nullptr;
	size_t m_length = 0;

	const uint8_t* data() const {return m_ptr;}
	size_t size() const {return m_length;}
};

class FileData
{
public:
	FileData() : m_data(DataOwner()) {}
	FileData(DataOwner data) : m_data(std::move(data)) {}
	FileData(DataPointer data) : m_data(std::move(data)) {}
	FileData(const FileData&) = delete;
	FileData(FileData&&) = default;

	const uint8_t* data() const { return std::visit([](const auto& data) {return data.data();}, m_data); }
	const char* charData() const { return reinterpret_cast<const char*>(data()); }
	size_t size() const { return std::visit([](const auto& data) {return data.size();}, m_data); }

	FileData& operator=(FileData&&) = default;

private:
	std::variant<DataOwner, DataPointer> m_data;
};


class FileReader {
public:
	virtual ~FileReader() {}

	virtual void read(void* output, size_t count) = 0;
	virtual FileData getDataView(size_t count) = 0;
	virtual void seek(long offset, int whence) = 0;
	virtual long tell() = 0;

	template <typename T>
	T readValue() {
		static_assert(std::is_arithmetic_v<T>, "FileReader::readValue only works with integers and floats.");
		T value; read(&value, sizeof(T)); return value;
	}
};

class IOFileReader : public FileReader
{
public:
	IOFileReader(const std::filesystem::path& path);
	~IOFileReader();

	void read(void* output, size_t count) override;
	FileData getDataView(size_t count) override;
	void seek(long offset, int whence) override;
	long tell() override;

private:
	FILE* m_file;
};

class MemFileReader : public FileReader
{
public:
	MemFileReader(const void* data, size_t length);
	~MemFileReader();

	void read(void* output, size_t count) override;
	FileData getDataView(size_t count) override;
	void seek(long offset, int whence) override;
	long tell() override;

private:
	const uint8_t* m_dataStart;
	const uint8_t* m_dataEnd;
	const uint8_t* m_cursor;
};

struct BCPFileData
{
	uint32_t offset, endos, size, unk, form;
};

struct BCPFile
{
	uint32_t id;
	uint64_t time;
	std::string name;
};

class BCPWriter
{
private:
	FILE * file;
	std::vector<BCPFileData> ftable;

	void write8(uint8_t n) { fwrite(&n, 1, 1, file); }
	void write16(uint16_t n) { fwrite(&n, 2, 1, file); }
	void write32(uint32_t n) { fwrite(&n, 4, 1, file); }

public:
	struct WDirectory
	{
		std::vector<WDirectory*> dirs;
		std::vector<BCPFile> files;
		std::string name;
		BCPWriter *writer;

		WDirectory* addDir(const char *name);
		void insertFile(uint32_t id, const char *name);
		~WDirectory();

		void write();
	};
	WDirectory root;

	BCPWriter(const char *fn);
	uint32_t createFile(const void *pnt, uint32_t siz);
	void finalize();
	void copyFile(const char *fn);
};

extern std::filesystem::path g_gamePath;
extern bool g_allowBCPPatches, g_allowDataDirectory, g_macFileNamesFallbackEnabled;

void LoadBCP(const char *fn);
FileData LoadFile(const char *fn);
//void TestBCP();
int FileExists(const char *fn);
std::vector<std::string> ListFiles(const char *dn);
std::vector<std::string> ListDirectories(const char *dn);
//void SetGameDir();
