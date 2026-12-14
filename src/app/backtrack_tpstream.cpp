#include "../backtracking/Backtracking.h"
#include <format>

LoggerInit([]{  Logger::getUserHeader() << "[" << FILENAME << "]";});

int main(int argc, char* argv[]) {
    // Ensure parameters are loaded
    ParametersManager::getInstance().loadParameters();
    
    CmdLineParser clp;
    clp.getDescription() << "> backtrack app - extract TPs and attach truth, writing *_tps_bktr<N>.root files (N: backtracker_error_margin)."<< std::endl;
    clp.addDummyOption("Main options");
    clp.addOption("json",    {"-j", "--json"}, "JSON file containing the configuration");
    clp.addOption("outFolder", {"--output-folder"}, "Output folder path (default: data)");
    clp.addOption("inputFile", {"-i", "--input-file"}, "Input file with list OR single ROOT file path (overrides JSON inputs)");
    clp.addOption("bktrMargin", {"--bktr-margin"}, "Override backtracker_error_margin (int)");
    clp.addOption("maxFiles", {"--max-files"}, "Maximum number of files to process (overrides JSON max_files)");
    clp.addOption("skipFiles", {"--skip-files"}, "Number of files to skip at start (overrides JSON skip_files)");
    clp.addDummyOption("Triggers");
    clp.addTriggerOption("verboseMode", {"-v", "--verbose"}, "Run in verbose mode");
    clp.addTriggerOption("debugMode", {"-d", "--debug"}, "Run in debug mode (more detailed than verbose)");
    clp.addTriggerOption("overrideMode", {"-f", "--override"}, "Force reprocessing even if output already exists");
    clp.addDummyOption();
    LogInfo << clp.getDescription().str() << std::endl;
    LogInfo << "Usage: " << std::endl;
    LogInfo << clp.getConfigSummary() << std::endl << std::endl;
    clp.parseCmdLine(argc, argv);
    LogThrowIf( clp.isNoOptionTriggered(), "No option was provided." );

    // Set logging verbosity based on command line options
    if (clp.isOptionTriggered("debugMode")) debugMode = true; // global variable
    if (clp.isOptionTriggered("verboseMode")) verboseMode = true; // global variable
    bool overrideMode = clp.isOptionTriggered("overrideMode");

    std::string json = clp.getOptionVal<std::string>("json");
    LogInfo << "Loading JSON config: " << json << std::endl;
    std::ifstream i(json);
    LogThrowIf(!i.good(), "Failed to open JSON config: " << json);
    nlohmann::json j; i >> j;
    
    // Determine backtracker_error_margin value: CLI > JSON > default from parameters/timing.h
    std::string tp_tree_path; 
    #ifdef STANDARD_FORMAT
    tp_tree_path = "triggerAna/TriggerPrimitives/tpmakerTPCsimpleThr__TPGen";
    #else
    tp_tree_path = "triggerAnaDumpTPs/TriggerPrimitives/tpmakerTPC__TriggerAnaTree1x2x2";
    #endif
    if (j.contains("tp_tree_path")) {
        try { tp_tree_path = j.at("tp_tree_path").get<std::string>(); }
        catch (...) { /* ignore and keep default */ }
    }
    LogInfo << "Using TP tree path: " << tp_tree_path << std::endl;
    int bktr_margin = backtracker_error_margin; // from parameters/timing.h
    if (j.contains("backtracker_error_margin")) {
        try { bktr_margin = j.at("backtracker_error_margin").get<int>(); }
        catch (...) { /* ignore and keep default */ }
    }

    if (clp.isOptionTriggered("bktrMargin")) {
        bktr_margin = clp.getOptionVal<int>("bktrMargin");
    }
    
    LogInfo << "Using backtracker_error_margin: " << bktr_margin << std::endl;
    auto is_tpstream = [](const std::string& path){
        std::string basename = path.substr(path.find_last_of("/\\") + 1);
        return basename.length() >= 14 && basename.substr(basename.length()-14) == "_tpstream.root";
    };
    // HMS - close the file (also needs to support "root:")
    auto file_exists = [](const std::string& path){ std::ifstream f(path); bool ok =  f.good(); f.close(); return ok;};

    std::vector<std::string> filenames;
    filenames.reserve(64); // arbitrary, could reconsider TODO

    // Priority 1: CLI --input-file
    if (clp.isOptionTriggered("inputFile")) {
        std::string in = clp.getOptionVal<std::string>("inputFile");
        LogInfo << "Input specified on CLI: " << in << std::endl;
        if (file_exists(in)) {
            if (is_tpstream(in)) filenames.push_back(in);
            else {
                // Treat as list file
                std::ifstream infile(in);
                std::string line;
                while (std::getline(infile, line)) {
                    if (line.size() >= 3 && line.substr(0,3) == "###") break;
                    if (line.empty() || line[0] == '#') continue;
                    if (!file_exists(line)) { LogWarning << "Skipping (missing): " << line << std::endl; continue; }
                    if (!is_tpstream(line)) { LogWarning << "Skipping (not *_tpstream.root): " << line << std::endl; continue; }
                    filenames.push_back(line);
                }
            }
        } else {
            LogError << "CLI input path does not exist: " << in << std::endl;
        }
    }

    // Get skip/max parameters (CLI overrides JSON)
    int skip_files = j.value("skip_files", 0);
    int max_files = j.value("max_files", -1);
    int maxcount = j.value("maxcount", -1); 
    int skipevent = j.value("skipevent", -1); 

    LogInfo << "Initial skip_files: " << skip_files << ", max_files: " << max_files << ", maxcount: " << maxcount << std::endl;
    // legacy, will be ignored if skip_files/max_files are set
    
    if (clp.isOptionTriggered("skipFiles")) {
        skip_files = clp.getOptionVal<int>("skipFiles");
    }
    if (clp.isOptionTriggered("maxFiles")) {
        max_files = clp.getOptionVal<int>("maxFiles");
    }

    // If no CLI, use utility function for JSON-based file finding with tpstream basename logic
    if (filenames.empty()) {
        filenames = find_input_files_by_tpstream_basenames(j, "tpstream", skip_files, max_files);
    }

    LogInfo << "Number of valid files (after skip/max): " << filenames.size() << std::endl;
    LogThrowIf(filenames.empty(), "No valid input files.");

    // Output folder: CLI outFolder > JSON tps_folder > Auto-generate from main_folder/signal_folder
    std::string outfolder;
    if (clp.isOptionTriggered("outFolder")) {
        outfolder = clp.getOptionVal<std::string>("outFolder");
    } else if (j.contains("tps_folder") && !j["tps_folder"].get<std::string>().empty()) {
        try { outfolder = j.at("tps_folder").get<std::string>(); } catch (...) { /* ignore */ }
    } else if (j.contains("sig_folder") && !j["sig_folder"].get<std::string>().empty()) {
        try { outfolder = j.at("sig_folder").get<std::string>(); } catch (...) { /* ignore */ }
    } else if (j.contains("outputFolder") && !j["outputFolder"].get<std::string>().empty()) {
        try { outfolder = j.at("outputFolder").get<std::string>(); } catch (...) { /* ignore */ }
    }
    
    if (outfolder.empty()) {
        // Auto-generate from main_folder or signal_folder
        if (j.contains("main_folder") && !j["main_folder"].get<std::string>().empty()) {
            outfolder = (std::filesystem::path(j["main_folder"].get<std::string>()) / "tps").string();
        } else if (j.contains("signal_folder") && !j["signal_folder"].get<std::string>().empty()) {
            outfolder = (std::filesystem::path(j["signal_folder"].get<std::string>()) / "tps").string();
        } else {
            // Fallback to tpstream_folder location
            outfolder = j.value("tpstream_folder", std::string("."));
            // Remove trailing slash if present
            if (!outfolder.empty() && outfolder.back() == '/') {
                outfolder.pop_back();
            }
        }
    }
    
    // Ensure output folder exists
    if (!ensureDirectoryExists(outfolder)) {
        LogError << "Failed to create output folder: " << outfolder << std::endl;
        return 1;
    }
    
    LogInfo << "Output folder (pure signal TPs): " << outfolder << std::endl;

    std::vector<std::string> output_files;

    std::map<ULong_t, std::vector<TriggerPrimitive>> tps;
    std::map<ULong_t, std::vector<TrueParticle>> true_particles;
    std::map<ULong_t, std::vector<Neutrino>> neutrinos;

    // Effective time window for TP<->truth association in TDC ticks (base 1 TPC sample + margin in TPC samples)
    int effective_time_window = (1 + bktr_margin) * conversion_tdc_to_tpc;
    LogInfo << "Effective time window (TDC ticks): " << effective_time_window << " (conversion_tdc_to_tpc=" << conversion_tdc_to_tpc << ")" << std::endl;

    int channel_tolerance = 0; // default fallback
    if (j.contains("backtracker_channel_tolerance")) {
        try { channel_tolerance = j.at("backtracker_channel_tolerance").get<int>(); }
        catch (...) { LogWarning << "Invalid backtracker_channel_tolerance in JSON, keeping default (50)." << std::endl; }
    }
    LogInfo << "Channel tolerance (channels): " << channel_tolerance << std::endl;

    int done_files = 0;
    TFile* file;

    for (auto& filename : filenames) {

        done_files++;

        GenericToolbox::displayProgressBar(done_files, filenames.size(), "Processing files...");

        // Compute expected output path early to allow skip-if-exists behavior
        std::string input_basename = filename.substr(filename.find_last_of("/\\") + 1);
        input_basename = input_basename.substr(0, input_basename.length() - 14); // remove _tpstream.root
        std::ostringstream suffix;
        //std::string skipper = sprintf("_s%4d_l%4d",skipevent,maxcount);
        std::string skipper =std::format("_s{}_l{}",skipevent,maxcount);
        if (bktr_margin != standard_backtracker_error_margin) {
            suffix << skipper << "_bktr" << bktr_margin << "_tps.root";
        } else {
            suffix << skipper <<"_tps.root";
        }
        std::string out = outfolder + "/" + input_basename + suffix.str();
        // Use absolute path for output
        std::error_code _ec_abs;
        std::filesystem::path out_abs_p = std::filesystem::absolute(std::filesystem::path(out), _ec_abs);
        std::string out_abs = _ec_abs ? out : out_abs_p.string();

        // Skip processing if output already exists and override is not set
        if (!overrideMode && file_exists(out_abs)) {
            LogInfo << "Output already exists, skipping: " << out_abs 
                    << " (use --override to force reprocessing)" << std::endl;
            done_files--;
            output_files.push_back(out_abs);
            continue;
        }

        if (verboseMode) LogInfo << "Reading file: " << filename << std::endl;
        // count events
        // using this tree just because it's the smallest
        std::string MCtree_path;
        #ifdef STANDARD_FORMAT
        MCtree_path = "triggerAna/mctruths";
        #else
        MCtree_path = "triggerAnaDumpTPs/mctruths";
        #endif
        file = TFile::Open(filename.c_str());
        if (!file || file->IsZombie()) { LogError << "Failed to open file: " << filename << std::endl; continue; }
        // TTree *TPtree = dynamic_cast<TTree*>(file->Get(TPtree_path.c_str()));
        // if (!TPtree) { LogError << "Tree not found: " << TPtree_path << std::endl; file->Close(); delete file; continue; }
        TTree *MCtree = dynamic_cast<TTree*>(file->Get(MCtree_path.c_str()));
        int n_events = 0;
        UInt_t this_event_number = 0;
        UInt_t this_run_number = 0;
        if (!MCtree) { LogError << "Tree not found: " << MCtree_path << std::endl; file->Close(); delete file; continue; }
        int therun = -1;
        int theevent = -1;
        //std::set<UInt_t> unique_events;
        std::vector<ULong_t> unique_events;
        int evcount = 0;
        if (MCtree) {
            

            MCtree->SetBranchAddress("event", &this_event_number);
            MCtree->SetBranchAddress("run", &this_run_number);
            ULong_t an_event_index=-1;
            for (Long64_t i = 0; i < MCtree->GetEntries(); ++i) {
                MCtree->GetEntry(i);
                //std::cout << "check event" << i << this_run_number << " " << this_event_number << std::endl;
                
                ULong_t event_index = this_event_number+this_run_number*1000000;
                
                if (event_index != an_event_index){
                    evcount++;
                    an_event_index = event_index;
                    if (evcount <= skipevent && skipevent > -1){
                        //if (debugMode) 
                        LogDebug << "Skipping event " << event_index << " " << an_event_index << " " << evcount << std::endl;
                        continue;
                    }
                    unique_events.push_back(event_index);
                
                    
                    //unique_events.insert(event_index);
                    
                    LogDebug << "Adding event " << event_index << " " << evcount << std::endl;
                    if ( evcount >= maxcount+skipevent && maxcount > 0) {
                        LogInfo << "reached " << maxcount << " events, breaking loop after maxcount iterations." << std::endl;
                        break;
                    }
                    
                }
                
            }
        }
        n_events = unique_events.size();
        if (verboseMode) LogInfo << " Found " << n_events << " between" << skipevent << " and " << skipevent+maxcount << " in tree: " << MCtree_path << std::endl;
        
        for (auto event_index:unique_events){
            std::cout << "event set" << event_index << std::endl;
        }
        // MCtree->GetEntry(0);
        // int first_event = this_event_number;unique events in t

        if (verboseMode) LogInfo << "Number of events in file: " << n_events << std::endl;
        file->Close(); delete file; file = nullptr;

        tps.clear(); true_particles.clear(); neutrinos.clear();
        //std::string treepath = "triggerAnaDumpTPs/TriggerPrimitives/tpmakerTPC__TriggerAnaTree1x2x2";
        file = TFile::Open(filename.c_str());

        for (auto event_index:unique_events){
            if (verboseMode) LogInfo << "Reading event " << event_index << std::endl;
            if (debugMode) LogDebug << "Beginning read_tpstream for event " << event_index << std::endl;
            int run_number = event_index/1000000;
            int event_number = event_index%1000000;
            read_tpstream(
                filename,
                file,
                tps[event_index],
                true_particles[event_index],
                neutrinos[event_index],
                tp_tree_path,
                maxcount,
                skipevent,
                /*noMatchingMode*/false,
                /*supernova_option*/0,
                event_number,
                run_number,
                static_cast<double>(effective_time_window),
                channel_tolerance
            );

            // Summarise direct TP-to-truth associations built inside read_tpstream
            int matched_tps_counter = 0;
            for (const auto& tp : tps.at(event_index)) {
                if (tp.GetTrueParticle() != nullptr) { matched_tps_counter++; }
            }
            if (verboseMode) LogInfo << "Matched " << matched_tps_counter << "/" << tps.at(event_index).size() 
                << " TPs to true particles via SimIDE association." << std::endl;
                    
            if (debugMode) {
                LogDebug << "Event " << event_index << " processing complete with " 
                         << tps.at(event_index).size() << " TPs and " 
                         << true_particles.at(event_index).size() << " true particles" << std::endl;
            }
            //std::cout << print_tps(tps, true_particles, neutrinos, event_index) << std::endl;
        }

        // write *_tps_bktr<N>.root where N is backtracker_error_margin
        if (verboseMode) LogInfo << "Writing output to: " << out_abs << std::endl;
        write_tps(out_abs, tps, true_particles, neutrinos);
        output_files.push_back(out_abs);
    }
    //file->Close();

    LogInfo << "\nList of output files (" << output_files.size() << "):" << std::endl;
    for (size_t i = 0; i < std::min<size_t>(10, output_files.size()); ++i) {
        LogInfo << " - " << output_files[i] << std::endl;
    }
    if (output_files.size() > 10) {
        LogInfo << " ... (" << output_files.size() - 10 << " more files not shown)" << std::endl;
    }

    return 0;
}
