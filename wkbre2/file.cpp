// wkbre2 - WK Engine Reimplementation
// (C) 2021 AdrienTD
// Licensed under the GNU General Public License 3

#include "wkbre2.h"
#include "file.h"
#include "util/util.h"
#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include "util/StriCompare.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#endif

extern "C" {

//#include "lzrw_headers.h" // This redefines some types from the Windows API :/
// Instead we will define a part of the LZRW header directly here:
#define COMPRESS_ACTION_IDENTITY   0
#define COMPRESS_ACTION_COMPRESS   1
#define COMPRESS_ACTION_DECOMPRESS 2

#define COMPRESS_OVERRUN 1024
#define COMPRESS_MAX_COM 0x70000000
#define COMPRESS_MAX_ORG (COMPRESS_MAX_COM-COMPRESS_OVERRUN)

#define COMPRESS_MAX_STRLEN 255

void compress(unsigned short action, unsigned char *wrk_mem, unsigned char *src_adr, unsigned int src_len, unsigned char *dst_adr, unsigned int *p_dst_len);

}

#include <bzlib.h>

#define MEM_REQ ( 4096*sizeof(char*) + 16 + 16 ) // TODO: Check if correct, there are rare crashes of mem corruption!!!

struct BCPDirectory
{
	BCPDirectory *dirs; int ndirs;
	BCPFile *files; int nfiles;
	std::string name;
	BCPDirectory *parent;
};

struct BCPReader
{
	std::unique_ptr<FileReader> bcpfile;
	int fentof;
	int nfiles, ftsize;
	BCPFileData *fent;
	int bcpver;
	BCPDirectory bcproot;

	std::string BCPReadString();
	void LookAtDir(BCPDirectory *bd, int isroot, BCPDirectory *prev);
	BCPReader(const std::filesystem::path& bcpPath);
	FileData ExtractFile(int id);
	BCPFile *getFile(const char *fn);
	BCPDirectory *getDirectory(const char *dn);
	std::optional<FileData> loadFile(const char *fn);
	bool fileExists(const char *fn);
	void listFileNames(const char *dn, std::vector<std::string>& gsl);
	void listDirectories(const char *dn, std::vector<std::string>& gsl);
};

std::filesystem::path g_gamePath = ".";
bool g_allowBCPPatches = false, g_allowDataDirectory = true, g_macFileNamesFallbackEnabled = true;
std::vector<BCPReader*> bcpacks;

static FILE* FsOpen(const std::filesystem::path& filePath, const char* mode)
{
#ifdef _WIN32
	FILE* file = nullptr;
	auto error = _wfopen_s(&file, filePath.c_str(), std::wstring(mode, mode + strlen(mode)).c_str());
	return (error == 0) ? file : nullptr;
#else
	return fopen(filePath.c_str(), mode);
#endif
}

std::string BCPReader::BCPReadString()
{
	uint8_t cs = bcpfile->readValue<uint8_t>();
	std::string str(cs, 0);
	if (bcpver == 0) {
		bcpfile->read(str.data(), cs);
	}
	else {
		// TODO: Correct Unicode handling
		std::u16string temp(cs, 0);
		bcpfile->read(temp.data(), cs * 2);
		for (size_t i = 0; i < cs; i++) {
			str[i] = static_cast<char>(temp[i]);
		}
	}
	return str;
}

void BCPReader::LookAtDir(BCPDirectory *bd, int isroot, BCPDirectory *prev)
{
	if(!isroot) bd->name = BCPReadString();
	bd->parent = prev;
	bd->nfiles = bcpfile->readValue<int32_t>();
	if(bd->nfiles)
	{
		bd->files = new BCPFile[bd->nfiles];
		for(int i = 0; i < bd->nfiles; i++)
		{
			bd->files[i].id = bcpfile->readValue<uint32_t>();
			bcpfile->read(&bd->files[i].time, 8);
			bd->files[i].name = BCPReadString();
		}
	}
	bd->ndirs = bcpfile->readValue<int32_t>();
	if(bd->ndirs)
	{
		bd->dirs = new BCPDirectory[bd->ndirs];
		for(int i = 0; i < bd->ndirs; i++)
			LookAtDir(&bd->dirs[i], 0, bd);
	}
}

BCPReader::BCPReader(const std::filesystem::path& bcpPath)
{
	nfiles = 0;

	bcpfile = std::make_unique<IOFileReader>(g_gamePath / bcpPath);
	if(!bcpfile) ferr("Cannot load BCP file.");
	bcpfile->seek(9, SEEK_SET);
	bcpver = bcpfile->readValue<char>() - '0';
	bcpfile->seek(0x30, SEEK_SET);
	fentof = bcpfile->readValue<int32_t>();
	ftsize = bcpfile->readValue<int32_t>();

	bcpfile->seek(fentof, SEEK_SET);
	nfiles = bcpfile->readValue<int32_t>();
	fent = (BCPFileData*)malloc(nfiles*20);
	if(!fent) ferr("Failed to allocate memory for the file position/size table.");
	bcpfile->read(fent, nfiles*20);

	bcpfile->seek(fentof+4+nfiles*20, SEEK_SET);
	LookAtDir(&bcproot, 1, &bcproot);
}

FileData BCPReader::ExtractFile(int id)
{
	if (fent[id].size == 0) {
		DataPointer data;
		data.m_ptr = nullptr;
		data.m_length = 0;
		return data;
	}

	const int compressedSize = fent[id].endos - fent[id].offset;
	FileData compressedData;

	static std::mutex bcpmutex; // TODO: Per-BCP mutex
	{
		const std::lock_guard<std::mutex> bml(bcpmutex);
		bcpfile->seek(fent[id].offset, SEEK_SET);
		compressedData = bcpfile->getDataView(compressedSize);
	}

	switch(fent[id].form)
	{
		case 1: // Uncompressed
			return compressedData;

		case 2: // Zero-sized file
			break;

		case 3: { // bzip2-compressed file
			DataOwner data;
			data.m_data = std::make_unique<uint8_t[]>(fent[id].size);
			data.m_length = fent[id].size;

			unsigned int destLen = data.m_length;
			int be = BZ2_bzBuffToBuffDecompress(reinterpret_cast<char*>(data.m_data.get()), &destLen, const_cast<char*>(compressedData.charData()), data.m_length, 0, 0);
			if(be != BZ_OK) ferr("Failed to decompress bzip2 file.");

			return data;
		}

		case 4: { // LZRW3-compressed file
			DataOwner data;
			data.m_data = std::make_unique<uint8_t[]>(fent[id].size + 256);
			data.m_length = fent[id].size;

			std::unique_ptr<unsigned char[]> ws = std::make_unique<unsigned char[]>(MEM_REQ);
			unsigned int destLen = data.m_length;
			compress(COMPRESS_ACTION_DECOMPRESS, ws.get(), const_cast<unsigned char*>(compressedData.data()), compressedSize, data.m_data.get(), &destLen);

			return data;
		}

		default:
			break;
	}

	ferr("Cannot load a file with an unknown format.");
}

BCPFile *BCPReader::getFile(const char *fn)
{
	char *p, *c; BCPDirectory *ad = &bcproot;
	std::string ftb = fn;
	p = (char*)ftb.c_str();
	for(auto &e : ftb)
		if(e == '/')
			e = '\\';
	while(1)
	{
lflp:		c = strchr(p, '\\');
		if(!c)
		{
			// A file!
			for(int i = 0; i < ad->nfiles; i++)
			if(!StrCICompare(p, ad->files[i].name))
			{
				// File found!
				return &ad->files[i];
			}
			break; // File not found.

		} else {
			// A directory!
			*c = 0;
			if(!strcmp(p, "."))
				{p = c+1; goto lflp;}
			if(!strcmp(p, ".."))
			{
				// Go one directory backwards
				p = c+1;
				ad = ad->parent;
				goto lflp;
			}
			for(int i = 0; i < ad->ndirs; i++)
			if(!StrCICompare(p, ad->dirs[i].name))
			{
				// Dir found!
				p = c+1;
				ad = &ad->dirs[i];
				goto lflp;
			}
			break; // Dir not found.
		}
	}
	return 0;
}

BCPDirectory *BCPReader::getDirectory(const char *dn)
{
	char *p, *c; BCPDirectory *ad = &bcproot;
	std::string ftb = dn;
	p = (char*)ftb.c_str();
	for (auto& e : ftb)
		if (e == '/')
			e = '\\';
	while(1)
	{
lflp:		c = strchr(p, '\\');
		if(c)
		{
			// A directory!
			*c = 0;
			if(!strcmp(p, "."))
				{p = c+1; goto lflp;}
			if(!strcmp(p, ".."))
			{
				// Go one directory backwards
				p = c+1;
				ad = ad->parent;
				goto lflp;
			}
			for(int i = 0; i < ad->ndirs; i++)
			if(!StrCICompare(p, ad->dirs[i].name))
			{
				// Dir found!
				p = c+1;
				ad = &ad->dirs[i];
				goto lflp;
			}
			return 0; // Dir not found.
		} else {
			// A directory!
			if(!*p) return ad;
			if(!strcmp(p, "."))
				return ad;
			if(!strcmp(p, ".."))
			{
				// Go one directory backwards
				ad = ad->parent;
				return ad;
			}
			for(int i = 0; i < ad->ndirs; i++)
			if(!StrCICompare(p, ad->dirs[i].name))
			{
				// Dir found!
				ad = &ad->dirs[i];
				return ad;
			}
			return 0; // Dir not found.
		}
	}
}

std::optional<FileData> BCPReader::loadFile(const char *fn)
{
	BCPFile *bf = getFile(fn);
	if(!bf)
		return std::nullopt;
	return ExtractFile(bf->id);
}

bool BCPReader::fileExists(const char *fn)
{
	BCPFile *bf = getFile(fn);
	return bf ? 1 : 0;
}

void BCPReader::listFileNames(const char *dn, std::vector<std::string>& gsl)
{
	BCPDirectory *ad = getDirectory(dn);
	if(!ad) return;
	for(int i = 0; i < ad->nfiles; i++)
		if (std::find_if(gsl.begin(), gsl.end(), [&](const std::string& s) { return !StrCICompare(s, ad->files[i].name); }) == gsl.end())
			gsl.push_back(ad->files[i].name);
}

void BCPReader::listDirectories(const char *dn, std::vector<std::string>& gsl)
{
	BCPDirectory *ad = getDirectory(dn);
	if(!ad) return;
	for(int i = 0; i < ad->ndirs; i++)
		if (std::find_if(gsl.begin(), gsl.end(), [&](const std::string& s) { return !StrCICompare(s, ad->dirs[i].name); }) == gsl.end())
			gsl.push_back(ad->dirs[i].name);
}

BCPReader *mainbcp;

IOFileReader::IOFileReader(const std::filesystem::path& path) {
	m_file = FsOpen(path, "rb");
}
IOFileReader::~IOFileReader() {
	fclose(m_file);
}
void IOFileReader::read(void* output, size_t count) {
	fread(output, count, 1, m_file);
}
FileData IOFileReader::getDataView(size_t count) {
	DataOwner data;
	data.m_data = std::make_unique<uint8_t[]>(count);
	data.m_length = count;
	fread(data.m_data.get(), count, 1, m_file);
	return data;
}
void IOFileReader::seek(long offset, int whence) {
	fseek(m_file, offset, whence);
}
long IOFileReader::tell() {
	return ftell(m_file);
}

MemFileReader::MemFileReader(const void* data, size_t length) {
	m_dataStart = static_cast<const uint8_t*>(data);
	m_dataEnd = m_dataStart + length;
	m_cursor = m_dataStart;
}
MemFileReader::~MemFileReader() = default;
void MemFileReader::read(void* output, size_t count) {
	memcpy(output, m_cursor, count);
	m_cursor += count;
}
FileData MemFileReader::getDataView(size_t count) {
	DataPointer data;
	data.m_ptr = m_cursor;
	data.m_length = count;
	return data;
}
void MemFileReader::seek(long offset, int whence) {
	switch(whence) {
		case SEEK_SET:
			m_cursor = m_dataStart + offset;
			break;
		case SEEK_CUR:
			m_cursor += offset;
			break;
		case SEEK_END:
			m_cursor = m_dataEnd - offset;
			break;
	}
}
long MemFileReader::tell() {
	return static_cast<long>(m_cursor - m_dataStart);
}


void LoadBCP(const char *fn)
{
	//mainbcp = new BCPack(fn);

	if(!g_allowBCPPatches)
		{bcpacks.push_back(new BCPReader(fn)); return;}
#ifdef _WIN32
	HANDLE hf; WIN32_FIND_DATAW fnd;
	auto filter = g_gamePath / "*.bcp";
	hf = FindFirstFileW(filter.c_str(), &fnd);
	if(hf == INVALID_HANDLE_VALUE) return;
	do {
		bcpacks.push_back(new BCPReader(fnd.cFileName));
	} while(FindNextFileW(hf, &fnd));
#endif
}

BCPReader *GetBCPWithMostRecentFile(const char *fn)
{
	BCPReader *bestpack = 0; uint64_t besttime = 0;
	for(BCPReader *t : bcpacks)
	{
		BCPFile *f = t->getFile(fn);
		if(!f) continue;
		if(f->time >= besttime)
		{
			bestpack = t;
			besttime = f->time;
		}
	}
	return bestpack;
}

std::string GetMacName(const char *fn)
{
	if (const char *sh = strrchr(fn, '\\'))
	{
		sh += 1;
		if (strlen(sh) > 31)
		{
			const char *ext = strrchr(sh, '.');
			int mmplen = 31 - (ext ? strlen(ext) : 0) - 1;
			if (mmplen < 0) mmplen = 0;

			return std::string(fn, sh) + std::string(sh, mmplen) + '_' + ext;
		}
	}
	return {};
}

std::string portablePath(std::string p)
{
	for(char& c : p)
		if(c == '\\')
			c = '/';
	return p;
}

FileData LoadFile(const char *fn)
{
	BCPReader *bp = GetBCPWithMostRecentFile(fn);
	if(bp) {
		if(auto fileData = bp->loadFile(fn))
			return *std::move(fileData);
	}

	// File not found in the BCPs. Find it in the "data", "saved" and "redata" directories.
	const auto u8fn = std::filesystem::u8path(portablePath(fn));
	FILE *sf = 0;
	if(g_allowDataDirectory)
	{
		sf = FsOpen(g_gamePath / "data" / u8fn, "rb");
	}
	if(!sf)
	{
		sf = FsOpen(g_gamePath / "saved" / u8fn, "rb");
	}
#ifdef _WIN32
	if (!sf)
		if(HRSRC h = FindResourceA(NULL, fn, "REDATA"))
			if (HGLOBAL g = LoadResource(NULL, h))
			{
				void *p = LockResource(g);
				uint32_t siz = SizeofResource(NULL, h);
				void *mout = malloc(siz);
				memcpy(mout, p, siz);
				*out = (char*)mout;
				*outsize = siz;
				return;
			}
#endif
	if (!sf)
	{
		sf = FsOpen("redata" / u8fn, "rb");
	}
	if (!sf && g_macFileNamesFallbackEnabled)
		if (auto nfn = GetMacName(fn); !nfn.empty())
		{
			return LoadFile(nfn.c_str());
		}
	if(!sf)
		ferr("The file \"%s\" could not be found in the game directories/archives (data.bcp, saved, redata, data, ...).\n\nIf it is the first time you use this program, be sure that you have configured the GAME_DIR parameter in settings.txt . See help.htm for more details.", fn);
		//ferr("File cannot be found in data.bcp, in the \"saved\" folder and the \"redata\" directory.");
	fseek(sf, 0, SEEK_END);
	int ss = ftell(sf);
	fseek(sf, 0, SEEK_SET);

	DataOwner data;
	data.m_data = std::make_unique<uint8_t[]>(ss);
	data.m_length = ss;
	fread(data.m_data.get(), ss, 1, sf);
	fclose(sf);
	return data;
}

int FileExists(const char *fn)
{
	//if(mainbcp->fileExists(fn)) return 1;
	for(BCPReader *bcp : bcpacks)
		if(bcp->fileExists(fn))
			return 1;

	const auto u8fn = std::filesystem::u8path(portablePath(fn));

	// File not found in the BCPs. Find it in the "saved" and "redata" folder.
	if (std::filesystem::exists(g_gamePath / "saved" / u8fn))
		return 1;

#ifdef _WIN32
	if (FindResourceA(NULL, fn, "REDATA"))
		return 1;
#endif

	if (std::filesystem::exists("redata" / u8fn))
		return 1;

	if (g_allowDataDirectory) {
		if (std::filesystem::exists(g_gamePath / "data" / u8fn))
			return 1;
	}

	if (g_macFileNamesFallbackEnabled)
		if (auto nfn = GetMacName(fn); !nfn.empty()) {
			auto r = FileExists(nfn.c_str());
			return r;
		}
	return 0;
}

void FindFiles(const std::filesystem::path& filter, std::vector<std::string>& gsl)
{
#ifdef _WIN32
	HANDLE hf; WIN32_FIND_DATAW fnd;
	hf = FindFirstFileW(filter.c_str(), &fnd);
	if(hf == INVALID_HANDLE_VALUE) return;
	do {
		if (!(fnd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
			auto upath = std::filesystem::path(fnd.cFileName).u8string();
			if (std::find_if(gsl.begin(), gsl.end(), [&](const std::string& s) { return !StrCICompare(s, upath); }) == gsl.end()) {
				gsl.push_back(std::move(upath));
			}
		}
	} while(FindNextFileW(hf, &fnd));
#endif
}

std::vector<std::string> ListFiles(const char *dn)
{
	std::vector<std::string> gsl;

	//mainbcp->listFileNames(dn, gsl);
	for (BCPReader* bcp : bcpacks)
		bcp->listFileNames(dn, gsl);

	if (g_allowDataDirectory) {
		FindFiles(g_gamePath / "data" / dn / "*.*", gsl);
	}

	FindFiles(g_gamePath / "saved" / dn / "*.*", gsl);

	return gsl;
}

std::vector<std::string> ListDirectories(const char *dn)
{
	std::vector<std::string> gsl;
	for (BCPReader* bcp : bcpacks)
		bcp->listDirectories(dn, gsl);
	return gsl;
}

BCPWriter::WDirectory* BCPWriter::WDirectory::addDir(const char *name)
{
	WDirectory* nwd = new WDirectory;
	nwd->writer = writer;
	nwd->name = name;
	this->dirs.push_back(nwd);
	return nwd;
}

void BCPWriter::WDirectory::insertFile(uint32_t id, const char *name)
{
	files.emplace_back();
	BCPFile* wf = &files.back();
	wf->id = id;
	wf->name = name;
	wf->time = 0;
}

BCPWriter::WDirectory::~WDirectory()
{
	for (size_t i = 0; i < dirs.size(); i++)
		delete dirs[i];
}

BCPWriter::BCPWriter(const char *fn)
{
	file = fopen(fn, "wb");
	if (!file) ferr("Failed to create BCP for writing.");

	// Every mod is owned by BC
	fwrite("PAK File 2.01 (c) Black Cactus Games Limited \xAD\x91\xE4", 48, 1, file);

	// Placeholder, will be overwritten at the end
	write32(0); write32(0);

	root.writer = this;
}

uint32_t BCPWriter::createFile(const void *pnt, uint32_t siz)
{
	uint id = (uint)ftable.size();
	ftable.emplace_back();
	BCPFileData* e = &ftable.back();
	e->offset = ftell(file);
	e->size = siz;
	e->unk = 0;

	unsigned char *lzws = (unsigned char*)malloc(MEM_REQ);
	uint slz = siz + COMPRESS_OVERRUN; //4 + siz + (siz / 16) * 2 + 4;
	void *cplz = malloc(slz);
	compress(COMPRESS_ACTION_COMPRESS, lzws, (unsigned char*)pnt, siz, (unsigned char*)cplz, &slz);
	free(lzws);

	if (slz < siz) {
		e->form = 4;
		fwrite(cplz, slz, 1, file);
	}
	else {
		e->form = 1;
		fwrite(pnt, siz, 1, file);
	}
	free(cplz);

	e->endos = ftell(file);
	return id;
}

void BCPWriter::finalize()
{
	uint ftoff = ftell(file);
	write32((uint)ftable.size());
	for (uint i = 0; i < (uint)ftable.size(); i++)
	{
		BCPFileData& e = ftable[i];
		write32(e.offset);
		write32(e.endos);
		write32(e.size);
		write32(e.unk);
		write32(e.form);
	}
	root.write();
	uint eof = ftell(file);
	fseek(file, 48, SEEK_SET);
	write32(ftoff);
	write32(eof - ftoff);
	fclose(file);
}

void BCPWriter::WDirectory::write()
{
	writer->write32((uint)files.size());
	for (uint i = 0; i < (uint)files.size(); i++)
	{
		BCPFile &f = files[i];
		writer->write32(f.id);
		writer->write32(f.time & 0xFFFFFFFF);
		writer->write32(f.time >> 32);
		uint sl = f.name.size();
		writer->write8(sl);
		for (uint j = 0; j < sl; j++)
			writer->write16((unsigned char)f.name[j]);
	}
	writer->write32((uint)dirs.size());
	for (uint i = 0; i < (uint)dirs.size(); i++)
	{
		WDirectory *d = dirs[i];
		//WDirectory *d = dirs.at(i);
		uint sl = d->name.size();
		writer->write8(sl);
		for (uint j = 0; j < sl; j++)
			writer->write16((unsigned char)d->name[j]);
		dirs[i]->write();
	}
}

void BCPWriter::copyFile(const char *fn)
{
	BCPWriter::WDirectory *d = &root;
	std::string fncopy = fn;
	char *p = const_cast<char*>(fncopy.data());
	while (char *s = strchr(p, '\\')) {
		*s = 0;
		for (uint i = 0; i < (uint)d->dirs.size(); i++)
			if (!StrCICompare(d->dirs[i]->name, p)) {
				d = d->dirs[i];
				goto dirfnd;
			}
		d = d->addDir(p);
	dirfnd:
		p = s + 1;
	}
	const auto fileData = LoadFile(fn);
	uint id = createFile(fileData.data(), fileData.size());
	d->insertFile(id, p);
}
