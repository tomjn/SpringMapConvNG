/* This file is part of SpringMapConvNG (GPL v2 or later), see the LICENSE file */

#include "SMFMap.h"
#include <exception>
#include <iostream>
#include <string.h>

#include <stdlib.h>
#ifdef WIN32
#include <direct.h>
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif
void help(char** argv)
{
	std::cout << "Usage: " << std::endl;
	std::cout << argv[0] << " --help" << std::endl;
	std::cout << argv[0] << " -directory [directory where .smt files are] -mapfile [name of the smf file , NOT path ] [-mips]" << std::endl;
	std::cout << "  -mips  also write mip levels 1-3 as mip1.png, mip2.png and mip3.png" << std::endl;
}
int main(int argc, char** argv)
{
	if (argc == 1) {

		help(argv);
		return 1;
	} else {
		std::string mapdirectory;
		std::string mapfile;
		bool valid1 = false, valid2 = false;
		bool extractMips = false;
		for (int i = 1; i < argc; i++) {
			if (strlen(argv[i]) > 1) {
				if (argv[i][0] == '-') {
					if (strcmp(&argv[i][1], "-help") == 0) {
						goto help;
					} else if (strcmp(&argv[i][1], "directory") == 0) {
						valid1 = true;
						if (i + 1 < argc) {
							mapdirectory = argv[++i];
						} else {
							goto error;
						}
					} else if (strcmp(&argv[i][1], "mapfile") == 0) {
						if (i + 1 < argc) {
							mapfile = argv[++i];
						} else {
							goto error;
						}
						valid2 = true;

					} else if (strcmp(&argv[i][1], "mips") == 0) {
						extractMips = true;
					} else if (strncmp(&argv[i][1], "h", 1) == 0) // Help
					{
						goto error;
					}
				}
			}
		}

		if (valid1 && valid2)
			goto success;
	error:
		help(argv);
		return 1;
	help:
		help(argv);
		return 0;
	success:
#ifndef WIN32
		if (chdir(mapdirectory.c_str()))
#else
		if (_chdir(mapdirectory.c_str()))
#endif
		{
			std::cerr << "Cannot change working directory to " << mapdirectory << std::endl;
			return 1;
		}
		try {
			SMFMap* m = new SMFMap(mapfile, extractMips);
			m->SaveSourceFiles();
			delete m;
		} catch (CannotLoadSmfFileException&) {
			std::cerr << "Error: cannot open " << mapfile << std::endl;
			return 1;
		} catch (InvalidSmfFileException&) {
			std::cerr << "Error: " << mapfile << " is not a valid .smf file, or it is truncated" << std::endl;
			return 1;
		} catch (CannotOpenSmtFileException&) {
			std::cerr << "Error: cannot open a .smt tile file that " << mapfile << " lists" << std::endl;
			return 1;
		} catch (InvalidSmtFileException&) {
			std::cerr << "Error: a .smt tile file that " << mapfile << " lists is not valid" << std::endl;
			return 1;
		} catch (std::exception& e) {
			std::cerr << "Error: " << e.what() << std::endl;
			return 1;
		}
	}
}
