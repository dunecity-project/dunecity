#include <Game.h>
#include <GUI/dune/JoinRequestsWindow.h>
#include <GUI/dune/JoinProgressWindow.h>
#include <GUI/dune/InGameMenu.h>
#include <House.h>
#include <GameInitSettings.h>
#include <Network/NetworkManager.h>
#include <Network/RoomAdmissionClient.h>
#include <Menu/CrossplayMenu.h>
#include <Network/WorkshopGameContent.h>
#include <players/HumanPlayer.h>
#include <units/UnitBase.h>
#include <units/Harvester.h>
#include <units/RebelHarvester.h>
#include <SpatialGrid.h>
#include <misc/OMemoryStream.h>
#include <misc/IMemoryStream.h>
#include <fstream>
#include <filesystem>
#include <sstream>
#include <thread>
#include <chrono>

static std::string joinRead(const std::string& path) { std::ifstream f(path,std::ios::binary); return std::string(std::istreambuf_iterator<char>(f),{}); }
static void joinWrite(const std::string& path,const std::string& bytes) { { std::ofstream f(path+".tmp",std::ios::binary); f<<bytes; } std::filesystem::rename(path+".tmp",path); }
