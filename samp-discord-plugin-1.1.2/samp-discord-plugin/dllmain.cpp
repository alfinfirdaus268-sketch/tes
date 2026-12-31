#include <process.h>
#include "client.h"
#include "discord.h"
#include "query.h"
#include "http.h"

// GTA San Andreas 1.0 US: player money address.
// This plugin runs inside the GTA process, so the address is read locally.
static bool readPlayerMoney(int& money)
{
    const uintptr_t moneyAddress = 0xB7CE50;
    SIZE_T bytesRead = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(moneyAddress),
                             &money, sizeof(money), &bytesRead) && bytesRead == sizeof(money);
}

static std::string formatMoney(int money)
{
    const bool negative = money < 0;
    unsigned int value = negative
        ? static_cast<unsigned int>(-(static_cast<long long>(money)))
        : static_cast<unsigned int>(money);

    std::string digits = std::to_string(value);
    for (int position = static_cast<int>(digits.length()) - 3; position > 0; position -= 3)
        digits.insert(position, ".");

    // Format Indonesia: titik untuk ribuan, koma untuk 2 angka desimal.
    // Uang GTA berupa bilangan bulat, jadi desimalnya selalu 00.
    return std::string(negative ? "-$" : "$") + digits + ",00";
}

template <typename T>
static bool readMemory(uintptr_t address, T& value)
{
    SIZE_T bytesRead = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(address),
                             &value, sizeof(value), &bytesRead) && bytesRead == sizeof(value);
}

// Nama pemain lokal dari memori SA-MP 0.3.DL-R1.
// Mengembalikan false jika versinya lain atau pemain belum masuk server.
static bool readPlayerName(std::string& name)
{
    const uintptr_t samp = reinterpret_cast<uintptr_t>(GetModuleHandleA("samp.dll"));
    if (!samp) return false;

    // Pastikan samp.dll benar-benar 0.3.DL-R1 (entry point 0xFDB60).
    IMAGE_DOS_HEADER dos;
    if (!readMemory(samp, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE) return false;
    IMAGE_NT_HEADERS32 nt;
    if (!readMemory(samp + dos.e_lfanew, nt) || nt.OptionalHeader.AddressOfEntryPoint != 0xFDB60)
        return false;

    // CNetGame -> pools -> player pool (alamat 32-bit).
    UINT32 netGame = 0, pools = 0, playerPool = 0;
    if (!readMemory(samp + 0x2ACA24, netGame) || !netGame) return false;
    if (!readMemory(netGame + 0x3DE, pools) || !pools) return false;
    if (!readMemory(pools + 0x8, playerPool) || !playerPool) return false;

    // std::string MSVC di playerPool+0x6: buffer 16 byte, panjang, kapasitas.
    const uintptr_t text = playerPool + 0x6;
    UINT32 length = 0, capacity = 0;
    if (!readMemory(text + 0x10, length) || !readMemory(text + 0x14, capacity)) return false;
    if (length == 0 || length > 24 || length > capacity) return false;

    uintptr_t data = text;
    if (capacity >= 16) {  // teks panjang disimpan lewat pointer
        UINT32 pointer = 0;
        if (!readMemory(text, pointer) || !pointer) return false;
        data = pointer;
    }

    char buffer[25] = { 0 };
    SIZE_T bytesRead = 0;
    if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(data),
                           buffer, length, &bytesRead) || bytesRead != length)
        return false;

    name.assign(buffer, length);
    return true;
}

static void process(void*)
{
	SAMP::ServerData data;
	WSADATA wsa;
	WSAStartup(MAKEWORD(2, 2), &wsa);
	Discord::initialize();
	if (SAMP::readServerData(GetCommandLine(), data)) {
		std::string logo = "logo";
		{
			std::stringstream httpResponseStream;
			if (
				HTTP::WebRequest(
					[&httpResponseStream](auto data, auto len)
					{
						httpResponseStream.write(data, len);
						return true;
					}, "Mozilla/5.0", "raw.githubusercontent.com", INTERNET_DEFAULT_HTTPS_PORT)
					.get("Hual/samp-discord-plugin/custom-logos/custom-logos.txt")
			   ) {
				logo = data.logoFromStream(httpResponseStream, logo);
			}
		}

		auto start = std::time(0);
		if (data.connect == SAMP::SAMP_CONNECT_SERVER) {
			SAMP::Query query(data.address, std::stoi(data.port));
			while (true) {
				SAMP::Query::Information information;
				if (query.info(information)) {
					auto fullAddress = data.address + ':' + data.port;
					auto players = std::to_string(information.basic.players) + "/" + std::to_string(information.basic.maxPlayers) + " players online";
					// Nama dari dalam game; kalau gagal, pakai nama dari command line (-n).
					std::string playerName = data.username;
					readPlayerName(playerName);

					auto info = "Playing " + information.gamemode + " as " + playerName + " in " + information.language + " (" + fullAddress + ")";

					int money = 0;
					std::string presenceState = playerName;
					if (readPlayerMoney(money)) {
						presenceState += " | Money: " + formatMoney(money);
					}

					// Discord Rich Presence state is limited to 128 bytes.
					if (presenceState.length() > 127)
						presenceState.resize(127);

					auto image = logo;
					if (image == "logo") {
						if (information.basic.password) {
							image = "lock";
						}
						else if (information.basic.players < 10) {
							image = "tumbleweed";
						}
					}
					if (info.length() > 127)
						info.resize(127);
					Discord::update(start, presenceState, information.hostname, image, info, players);
					Sleep(15000-QUERY_DEFAULT_TIMEOUT*2);
				}
				else {
					Sleep(5000);
				}
			}
		}
		else if (data.connect == SAMP::SAMP_CONNECT_DEBUG) {
			while (true) {
				Discord::update(start, "localhost", "Debug server", "tumbleweed", "Playing debug mode in English", "Most likely 1 player online as it's debug mode");
				Sleep(15000);
			}
		}
	}
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID reserved)
{
    switch (reason)
    {
		case DLL_PROCESS_ATTACH: {
			DisableThreadLibraryCalls(module);
			_beginthread(&process, 0, nullptr);
			break;
		}
		case DLL_PROCESS_DETACH: {
			WSACleanup();
			break;
		}
    }
    return TRUE;
}
