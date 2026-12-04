// Standard C++ includes
#include <chrono>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <thread>

// ROOT includes
#include <TFile.h>
#include <TKey.h>

// Project includes
#include "CAConfiguration.hpp"
#include "CAUtilities.hpp"

namespace po = boost::program_options;

CAUtilities::Args CAUtilities::ParseArguments(int argc, char* argv[], const po::options_description* userOptions)
{
    po::options_description desc("Options");
    // clang-format off
    desc.add_options()
        ("help,h",       "Display this help message")
        ("config,c",     po::value<std::string>()->required(), "Experiment configuration file (TOML)")
        ("input,i",      po::value<std::vector<std::string>>()->multitoken(), "Input run file(s) or *.mvmelst.zip listfile(s) (also positional)")
        ("output,o",     po::value<std::string>(), "Output ROOT file (histograms)")
        ("threads,t",    po::value<int>()->default_value(static_cast<int>(CAConfiguration::kMaxThreads)), "Number of worker threads")
        ("caldir",       po::value<std::string>(), "Energy calibration directory (overrides config file)")
        ("gsfile,g",     po::value<std::string>(), "Gain match (.cags) file (overrides config file)")
        ("xtfile,x",     po::value<std::string>(), "Crosstalk matrix (.caxt) file (overrides config file)")
        ("max-events,n", po::value<long long>()->default_value(0), "Only sort the first N entries (0 = all)")
        ("tree-dir",     po::value<std::string>(), "Directory for run files converted from listfiles (overrides config file)")
        ("reconvert",    po::bool_switch(), "Convert listfiles again even if their run file already exists")
        ("convert-only", po::bool_switch(), "Only convert listfiles to run files, do not sort");
    // clang-format on
    if (userOptions) desc.add(*userOptions);

    po::positional_options_description pos;
    pos.add("input", -1);

    auto usage = [&]() {
        printf("Usage: %s -c <config.toml> [options] -o <output.root> <input.root> [more inputs...]\n\n", argv[0]);
        std::cout << desc << std::endl;
    };

    Args args;
    try
    {
        po::store(po::command_line_parser(argc, argv).options(desc).positional(pos).run(), args.vm);
        if (args.vm.count("help"))
        {
            usage();
            exit(EXIT_SUCCESS);
        }
        po::notify(args.vm);

        if (!args.vm.count("input")) throw po::error("at least one input file is required");
        if (!args.vm.count("output") && !args.vm["convert-only"].as<bool>())
            throw po::error("-o [ --output ] is required (unless --convert-only)");
        if (args.vm["threads"].as<int>() <= 0) throw po::error("-t [ --threads ] must be a positive integer");
        if (args.vm["max-events"].as<long long>() < 0) throw po::error("-n [ --max-events ] must be >= 0");
    } catch (const po::error& e)
    {
        std::cerr << "[ERROR] " << e.what() << "\n\n";
        usage();
        exit(EXIT_FAILURE);
    }

    args.configFile     = args.vm["config"].as<std::string>();
    args.inputFiles     = args.vm["input"].as<std::vector<std::string>>();
    args.outputFile     = args.vm.count("output") ? args.vm["output"].as<std::string>() : "";
    args.threadCount    = static_cast<unsigned int>(args.vm["threads"].as<int>());
    args.maxEvents      = args.vm["max-events"].as<long long>();
    args.calibrationDir = args.vm.count("caldir") ? args.vm["caldir"].as<std::string>() : "";
    args.gainMatchFile  = args.vm.count("gsfile") ? args.vm["gsfile"].as<std::string>() : "";
    args.xtalkFile      = args.vm.count("xtfile") ? args.vm["xtfile"].as<std::string>() : "";
    args.treeDir        = args.vm.count("tree-dir") ? args.vm["tree-dir"].as<std::string>() : "";
    args.reconvert      = args.vm["reconvert"].as<bool>();
    args.convertOnly    = args.vm["convert-only"].as<bool>();
    return args;
}

void CAUtilities::PrintConfiguration(const Args& args)
{
    std::cout << "--------------- Current Configuration ------------------" << std::endl;
    std::cout << "Config file:     " << args.configFile << std::endl;
    for (const auto& file : args.inputFiles) std::cout << "Input file:      " << file << std::endl;
    if (!args.outputFile.empty()) std::cout << "Output file:     " << args.outputFile << std::endl;
    if (!args.treeDir.empty()) std::cout << "Run file dir:    " << args.treeDir << std::endl;
    if (args.reconvert) std::cout << "Reconvert:       yes" << std::endl;
    if (args.convertOnly) std::cout << "Convert only:    yes" << std::endl;
    if (!args.calibrationDir.empty()) std::cout << "Calibration dir: " << args.calibrationDir << std::endl;
    if (!args.gainMatchFile.empty()) std::cout << "Gain match file: " << args.gainMatchFile << std::endl;
    if (!args.xtalkFile.empty()) std::cout << "Crosstalk file:  " << args.xtalkFile << std::endl;
    if (args.maxEvents > 0) std::cout << "Max events:      " << args.maxEvents << std::endl;
    std::cout << "Max threads:     " << args.threadCount << std::endl;
    std::cout << "--------------------------------------------------------" << std::endl;
}

void CAUtilities::DisplayProgressBar(const std::atomic<uint64_t>& processedEntries, uint64_t totalEntries,
                                     const std::atomic<bool>& done)
{
    const int barWidth = 50;
    auto      draw     = [&](uint64_t processed) {
        const double progress = totalEntries ? std::min(1.0, static_cast<double>(processed) / totalEntries) : 1.0;
        const int    pos      = static_cast<int>(barWidth * progress);
        std::cout << "[";
        for (int i = 0; i < barWidth; ++i) std::cout << (i < pos ? '=' : (i == pos ? '>' : ' '));
        std::cout << "] " << int(progress * 100.0) << "% (" << processed << "/" << totalEntries << ")\r";
        std::cout.flush();
    };

    while (!done)
    {
        draw(processedEntries);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    draw(processedEntries);
    std::cout << std::endl;
}

std::string CAUtilities::FindTreeName(const std::string& fileName)
{
    std::unique_ptr<TFile> file(TFile::Open(fileName.c_str()));
    if (!file || file->IsZombie()) return "";
    for (auto* obj : *file->GetListOfKeys())
    {
        auto* key = static_cast<TKey*>(obj);
        if (std::string(key->GetClassName()) == "TTree") return key->GetName();
    }
    return "";
}

std::vector<std::pair<std::string, std::vector<std::vector<double>>>>
    CAUtilities::ReadSectionedFile(const std::string& fileName)
{
    std::vector<std::pair<std::string, std::vector<std::vector<double>>>> data;
    std::ifstream                                                         inputFile(fileName);
    if (!inputFile.is_open()) throw std::runtime_error("[ERROR] Could not open file " + fileName);

    std::string line;
    while (std::getline(inputFile, line))
    {
        const size_t first = line.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) continue;

        if (line[first] == '#')
        {
            // "# <section>" starts a new section; the "# Channel ..." column header does not
            if (line.find("Channel") != std::string::npos) continue;
            std::string name = line.substr(first + 1);
            name.erase(0, name.find_first_not_of(" \t"));
            name.erase(name.find_last_not_of(" \t\r\n") + 1);
            data.emplace_back(name, std::vector<std::vector<double>>());
            continue;
        }

        if (data.empty()) data.emplace_back("", std::vector<std::vector<double>>()); // rows before any header
        std::istringstream  iss(line);
        std::vector<double> row;
        double              value;
        while (iss >> value) row.push_back(value);
        if (!row.empty()) data.back().second.push_back(row);
    }
    return data;
}
