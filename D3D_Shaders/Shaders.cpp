// Shaders.cpp : Defines the entry point for the console application.
//

#include "stdafx.h"
#include "Core/Logging/log.h"
#include <map>
#include <string>
#include <vector>
#include <iostream>
#include <direct.h>

using namespace std;

FILE *LogFile = nullptr;
LogVerbosity gLogVerbosity = LogVerbosity::DISABLED;
bool gLogDebug = false;

static vector<string> enumerateFiles(string pathName, string filter = "") {
	vector<string> files;
	WIN32_FIND_DATAA FindFileData;
	HANDLE hFind;
	string sName = pathName;
	sName.append(filter);
	hFind = FindFirstFileA(sName.c_str(), &FindFileData);
	if (hFind != INVALID_HANDLE_VALUE)	{
		string fName = pathName;
		fName.append(FindFileData.cFileName);
		files.push_back(fName);
		while (FindNextFileA(hFind, &FindFileData)) {
			fName = pathName;
			fName.append(FindFileData.cFileName);
			files.push_back(fName);
		}
		FindClose(hFind);
	}
	return files;
}

// Read a whole file, or return empty on failure. The size probe is checked
// (ftell can fail with -1) and a short read is treated as failure instead of silently returning a truncated buffer.
static bool readFile(string fileName, vector<byte> *out) {
	FILE* f;
	if (fopen_s(&f, fileName.c_str(), "rb") != 0 || f == nullptr)
		return false;

	if (fseek(f, 0L, SEEK_END) != 0) {
		fclose(f);
		return false;
	}
	const long fileSize = ftell(f);
	if (fileSize < 0) {
		fclose(f);
		return false;
	}
	if (fseek(f, 0L, SEEK_SET) != 0) {
		fclose(f);
		return false;
	}

	out->resize(fileSize);
	const size_t numRead = out->empty() ? 0 : fread(out->data(), 1, out->size(), f);
	fclose(f);
	if (numRead != out->size()) {
		out->clear();
		return false;
	}
	return true;
}

int _tmain(int argc, _TCHAR* argv[])
{
	const int shaderNo = 1;
	vector<string> gameNames;
	string pathName;
	vector<string> files;
	FILE* f;
	char cwd[MAX_PATH];
	char gamebuffer[10000];

	if (!_getcwd(cwd, MAX_PATH))
		return 1;
	vector<string> lines;
	fopen_s(&f, "gamelist.txt", "rb");
	if (f) {
		const size_t fr = ::fread(gamebuffer, 1, 10000, f);
		fclose(f);
		lines = stringToLines(gamebuffer, fr);
	}

	if (lines.size() > 0) {
		for (auto i = lines.begin(); i != lines.end(); i++) {
			gameNames.push_back(*i);
		}
	} else {
		gameNames.push_back(cwd);
	}
	for (DWORD i = 0; i < gameNames.size(); i++) {
		string gameName = gameNames[i];
		cout << gameName << ":" << endl;

		int progress = 0;
		pathName = gameName;
		pathName.append("\\ShaderCache\\");
		files = enumerateFiles(pathName, "????????????????-??.bin");
		if (files.size() > 0) {
			cout << "bin->asm: ";
			for (DWORD i = 0; i < files.size(); i++) {
				string fileName = files[i];

				vector<byte> buffer, ASM;
				if (!readFile(fileName, &buffer)) {
					cout << "\nFailed to read " << fileName << endl;
					continue;
				}
				if (FAILED(disassembler(&buffer, &ASM, nullptr))) {
					cout << "\nFailed to disassemble " << fileName << endl;
					continue;
				}

				fileName.erase(fileName.size() - 3, 3);
				fileName.append("txt");
				FILE* f;
				if (fopen_s(&f, fileName.c_str(), "wb") != 0 || f == nullptr) {
					cout << "\nFailed to open " << fileName << endl;
					continue;
				}
				fwrite(ASM.data(), 1, ASM.size(), f);
				fclose(f);
				
				int newProgress = static_cast<int>(50.0 * i / files.size());
				if (newProgress > progress) {
					cout << ".";
					progress++;
				}
			}
		}
		cout << endl;

		progress = 0;
		pathName = gameName;
		pathName.append("\\ShaderCache\\");
		files = enumerateFiles(pathName, "????????????????-??.txt");
		if (files.size() > 0) {
			cout << "asm->cbo: ";
			for (DWORD i = 0; i < files.size(); i++) {
				string fileName = files[i];

				vector<byte> ASM, BIN;
				if (!readFile(fileName, &ASM) || !readFile(fileName.substr(0, fileName.size() - 3) + "bin", &BIN)) {
					cout << "\nFailed to read " << fileName << endl;
					continue;
				}

				auto CBO = assembler(reinterpret_cast<vector<char>*>(&ASM), BIN);

				fileName.erase(fileName.size() - 3, 3);
				fileName.append("cbo");
				FILE* f;
				if (fopen_s(&f, fileName.c_str(), "wb") == 0 && f != nullptr) {
					fwrite(CBO.data(), 1, CBO.size(), f);
					fclose(f);
				} else {
					cout << "\nFailed to open " << fileName << endl;
				}

				int newProgress = static_cast<int>(50.0 * i / files.size());
				if (newProgress > progress) {
					cout << ".";
					progress++;
				}
			}
		}
		cout << endl;

		progress = 0;
		// Use gameName, not the inner loop index: the file loop shadows i,
		// so gameNames[i] would read the wrong game when ShaderCache was empty
		// (i left at files.size() == 0 from the shadowed loop).
		pathName = gameName;
		pathName.append("\\Mark\\");
		files = enumerateFiles(pathName, "*.bin");
		if (files.size() > 0) {
			cout << "bin->asm validate: ";
			for (DWORD i = 0; i < files.size(); i++) {
				string fileName = files[i];

				vector<byte> buffer, ASM;
				if (!readFile(fileName, &buffer)) {
					cout << "\nFailed to read " << fileName << endl;
					continue;
				}
				if (FAILED(disassembler(&buffer, &ASM, nullptr))) {
					cout << "\nFailed to disassemble " << fileName << endl;
					continue;
				}

				fileName.erase(fileName.size() - 3, 3);
				fileName.append("txt");
				FILE* f;
				if (fopen_s(&f, fileName.c_str(), "wb") == 0 && f != nullptr) {
					fwrite(ASM.data(), 1, ASM.size(), f);
					fclose(f);
				} else {
					cout << "\nFailed to open " << fileName << endl;
				}

				int newProgress = static_cast<int>(50.0 * i / files.size());
				if (newProgress > progress) {
					cout << ".";
					progress++;
				}
			}
		}
		cout << endl;

		writeLUT();
	}
	return 0;
}
