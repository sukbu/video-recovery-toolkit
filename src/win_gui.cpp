// Windows native interface. All media processing runs in the C++ engine on a worker thread.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <shellapi.h>
#include "engine.hpp"
#include "result_rows.hpp"
#include "run_progress.hpp"
#include <thread>
#include <memory>
#include <map>
#include <algorithm>
#include <optional>
#include <vector>
#include <stdexcept>
using namespace vrt;
namespace {
constexpr UINT event_message=WM_APP+42;
constexpr UINT_PTR sort_timer = 1;
constexpr UINT_PTR timing_timer = 2;
enum Id{SOURCE=100,OUTPUT,FFDIR,UNTRUNC,REFERENCE,SRC_FOLDER,SRC_FILE,OUT_FOLDER,FF_FOLDER,UN_FILE,REF_FILE,MODE,JOBS,RECURSIVE,REPAIR,AUTOREF,REENCODE,START,SELECTED,STOP,OPEN,RESULTS,STATUS,PROGRESS,VALIDATION,GPU,TIMING};
constexpr std::array<std::pair<const wchar_t*, int>, column_count> result_columns = {{
    {L"Source file", 310}, {L"Diagnosis", 150}, {L"Size", 90}, {L"Duration", 90},
    {L"Video", 230}, {L"Repair", 155}, {L"Details", 420}, {L"Recovered path", 300}
}};
struct App {
    HWND w{};std::map<int,HWND> c;std::vector<HWND> labels;std::vector<HWND> locked;std::atomic_bool cancel{false};std::thread worker;bool busy=false,closing=false;fs::path session;HFONT font=reinterpret_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    std::map<fs::path, ResultRow> rows;
    std::optional<ResultColumn> sort_column;
    bool sort_ascending = true;
    RunProgress timing;
} a;
std::wstring wtext(const std::string& s){if(s.empty())return {};int n=MultiByteToWideChar(CP_UTF8,0,s.data(),static_cast<int>(s.size()),nullptr,0);if(n<=0)return L"[Text conversion failed]";std::wstring w(n,L'\0');MultiByteToWideChar(CP_UTF8,0,s.data(),static_cast<int>(s.size()),w.data(),n);return w;}
std::wstring get(int id){auto h=a.c.at(id);int n=GetWindowTextLengthW(h);std::wstring s(n+1,L'\0');int l=GetWindowTextW(h,s.data(),n+1);s.resize(l);return s;}
void set(int id,const std::wstring& s){SetWindowTextW(a.c.at(id),s.c_str());}
void set(int id,const std::string& s){set(id,wtext(s));}
HWND control(int id,LPCWSTR cls,LPCWSTR title,DWORD style,DWORD ex=0){auto h=CreateWindowExW(ex,cls,title,WS_CHILD|WS_VISIBLE|style,0,0,10,10,a.w,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);SendMessageW(h,WM_SETFONT,reinterpret_cast<WPARAM>(a.font),TRUE);if(id)a.c[id]=h;return h;}
void label(LPCWSTR s){a.labels.push_back(control(0,L"STATIC",s,SS_LEFT));}
void place(HWND h,int x,int y,int w,int hgt){MoveWindow(h,x,y,std::max(1,w),hgt,TRUE);}
void place(int id,int x,int y,int w,int hgt=24){place(a.c.at(id),x,y,w,hgt);}
void checked(int id,bool v){SendMessageW(a.c.at(id),BM_SETCHECK,v?BST_CHECKED:BST_UNCHECKED,0);}
bool checked(int id){return SendMessageW(a.c.at(id),BM_GETCHECK,0,0)==BST_CHECKED;}
void combo(int id,const std::vector<std::wstring>& items,int initial){auto h=control(id,L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_TABSTOP|WS_VSCROLL);for(auto& s:items)SendMessageW(h,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(s.c_str()));SendMessageW(h,CB_SETCURSEL,initial,0);}
void button(int id,LPCWSTR title){control(id,L"BUTTON",title,WS_TABSTOP|BS_PUSHBUTTON);}
void checkbutton(int id,LPCWSTR title,bool v){control(id,L"BUTTON",title,WS_TABSTOP|BS_AUTOCHECKBOX);checked(id,v);}
fs::path pick_folder(){IFileDialog* dialog=nullptr;fs::path p;if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))))return p;DWORD opts=0;dialog->GetOptions(&opts);dialog->SetOptions(opts|FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST);if(SUCCEEDED(dialog->Show(a.w))){IShellItem* item=nullptr;if(SUCCEEDED(dialog->GetResult(&item))){PWSTR s=nullptr;if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&s))){p=s;CoTaskMemFree(s);}item->Release();}}dialog->Release();return p;}
fs::path pick_file(bool exe=false){std::vector<wchar_t> buf(32768);OPENFILENAMEW of{};of.lStructSize=sizeof(of);of.hwndOwner=a.w;of.lpstrFile=buf.data();of.nMaxFile=static_cast<DWORD>(buf.size());of.lpstrFilter=exe?L"Executables (*.exe)\0*.exe\0All files\0*.*\0":L"Video files\0*.mp4;*.mov;*.mkv;*.avi;*.webm;*.ts;*.m4v;*.wmv;*.flv\0All files\0*.*\0";of.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|OFN_EXPLORER;if(GetOpenFileNameW(&of))return fs::path(buf.data());return {};}
void source_changed(fs::path p){if(p.empty())return;set(SOURCE,p.wstring());std::error_code ec;set(OUTPUT,((fs::is_directory(p,ec)?p:p.parent_path())/"_VideoRecovery").wstring());}
void layout(int w,int h){int left=12,labelwidth=124,start=left+labelwidth,buttonw=112,g=6;int y=12;place(a.labels[0],left,y,w-24,24);y+=29;
    int editw=w-start-buttonw*2-3*g-left;
    place(a.labels[1],left,y+4,labelwidth,20);place(SOURCE,start,y,editw);place(SRC_FOLDER,start+editw+g,y,buttonw);place(SRC_FILE,start+editw+buttonw+2*g,y,buttonw);y+=29;
    for(auto line:std::vector<std::pair<int,int>>{{OUTPUT,OUT_FOLDER},{FFDIR,FF_FOLDER},{UNTRUNC,UN_FILE},{REFERENCE,REF_FILE}}){int k=line.first==OUTPUT?2:line.first==FFDIR?3:line.first==UNTRUNC?4:5;place(a.labels[k],left,y+4,labelwidth,20);place(line.first,start,y,editw+buttonw+g);place(line.second,start+editw+buttonw+2*g,y,buttonw);y+=29;}
    place(a.labels[6],left,y+4,64,20);place(MODE,left+66,y,145,180);place(a.labels[7],left+225,y+4,52,20);place(JOBS,left+278,y,65,180);place(RECURSIVE,left+358,y,180);y+=31;
    place(REPAIR,left,y,235);place(AUTOREF,left+245,y,270);place(REENCODE,left+520,y,235);y+=30;
    place(a.labels[8],left,y+4,126,20);place(VALIDATION,left+130,y,240,180);
    place(GPU,left+389,y,225);y+=30;
    place(START,left,y,120);place(SELECTED,left+128,y,160);place(STOP,left+296,y,110);place(OPEN,left+414,y,150);y+=32;
    place(PROGRESS,left,y,w-24,16);y+=23;place(RESULTS,left,y,w-24,std::max(80,h-y-61));
    place(STATUS,left,h-53,w-24,22);
    place(TIMING,left,h-29,w-24,22);
}
const ResultRow* selected_row() {
    const auto list = a.c.at(RESULTS);
    LVITEMW item{};
    item.iItem = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    item.mask = LVIF_PARAM;
    if (item.iItem < 0 || !ListView_GetItem(list, &item)) return nullptr;
    return reinterpret_cast<const ResultRow*>(item.lParam);
}

void update_repair_button() {
    EnableWindow(a.c.at(SELECTED), !a.busy && selected_row() != nullptr);
}

int CALLBACK compare_list_rows(LPARAM left, LPARAM right, LPARAM) {
    return compare_result_rows(*reinterpret_cast<const ResultRow*>(left),
                               *reinterpret_cast<const ResultRow*>(right), *a.sort_column, a.sort_ascending);
}

int find_row(HWND list, const ResultRow& row) {
    LVFINDINFOW search{};
    search.flags = LVFI_PARAM;
    search.lParam = reinterpret_cast<LPARAM>(&row);
    return ListView_FindItem(list, -1, &search);
}

void sort_results() {
    KillTimer(a.w, sort_timer);
    if (!a.sort_column) return;
    const auto list = a.c.at(RESULTS);
    const auto* selection = selected_row();
    ListView_SortItems(list, compare_list_rows, 0);
    if (selection && selected_row() != selection) {
        const int index = find_row(list, *selection);
        if (index >= 0) ListView_SetItemState(list, index, LVIS_SELECTED, LVIS_SELECTED);
    }
    update_repair_button();
}

void sort_by_column(int column) {
    if (column < 0 || column >= column_count) return;
    const auto clicked = static_cast<ResultColumn>(column);
    a.sort_ascending = a.sort_column != clicked || !a.sort_ascending;
    a.sort_column = clicked;
    sort_results();
    for (int i = 0; i < column_count; ++i) {
        std::wstring title = result_columns[i].first;
        if (i == column) title += a.sort_ascending ? L" \u25b2" : L" \u25bc";
        LVCOLUMNW header{};
        header.mask = LVCF_TEXT;
        header.pszText = title.data();
        ListView_SetColumn(a.c.at(RESULTS), i, &header);
    }
}

void add_row(const Record& r) {
    const auto list = a.c.at(RESULTS);
    const auto [position, inserted] = a.rows.try_emplace(r.path);
    auto& row = position->second;
    row.path = r.path;
    row.bytes = r.bytes;
    row.seconds = r.duration;
    auto note = r.note;
    if (!r.scan_decoder.empty()) note += " | Scan decoder: " + r.scan_decoder;
    if (!r.validation_decoder.empty()) note += " | Validation decoder: " + r.validation_decoder;
    row.cells = {r.path.wstring(), wtext(r.status), std::to_wstring(r.bytes / 1048576) + L" MiB",
                 r.duration < 0 ? L"-" : std::to_wstring(static_cast<long long>(r.duration)) + L" s",
                 wtext(r.video), wtext(r.repair), wtext(note), r.recovered.wstring()};

    // Keep item data attached to the file when visible row positions change.
    int index = inserted ? -1 : find_row(list, row);
    if (index < 0) {
        LVITEMW item{};
        item.mask = LVIF_TEXT | LVIF_PARAM;
        item.iItem = ListView_GetItemCount(list);
        item.pszText = row.cells[source_file].data();
        item.lParam = reinterpret_cast<LPARAM>(&row);
        index = ListView_InsertItem(list, &item);
        if (index < 0) return;
    }
    for (int i = 0; i < column_count; ++i) ListView_SetItemText(list, index, i, row.cells[i].data());
    if (a.sort_column) SetTimer(a.w, sort_timer, 200, nullptr);
}

void busy(bool b) {
    a.busy = b;
    for (auto h : a.locked) EnableWindow(h, !b);
    EnableWindow(a.c.at(STOP), b);
    update_repair_button();
}
void start(bool selected){if(a.busy)return;try{Options o;o.source=fs::path(get(SOURCE));o.output=fs::path(get(OUTPUT));o.ffdir=fs::path(get(FFDIR));o.untrunc=fs::path(get(UNTRUNC));o.reference=fs::path(get(REFERENCE));auto mode=SendMessageW(a.c.at(MODE),CB_GETCURSEL,0,0);o.mode=mode==1?"sample":mode==2?"packet":mode==3?"deep":"quick";o.jobs=static_cast<unsigned>(SendMessageW(a.c.at(JOBS),CB_GETCURSEL,0,0)+1);o.recursive=checked(RECURSIVE);o.repair=checked(REPAIR);o.auto_reference=checked(AUTOREF);o.reencode=checked(REENCODE);o.gpu=checked(GPU);o.validation=SendMessageW(a.c.at(VALIDATION),CB_GETCURSEL,0,0)==1?"deep":"sample";if (selected) {
        const auto* row = selected_row();
        if (!row) return;
        o.source = row->path;
        o.repair = true;
        o.force_repair = true;
        o.recursive = false;
        o.mode = "quick";
        o.jobs = 1;
    } else {
        KillTimer(a.w, sort_timer);
        ListView_DeleteAllItems(a.c.at(RESULTS));
        a.rows.clear();
    }
    if(o.source.empty())throw std::runtime_error("Select a source path first.");if(a.worker.joinable())a.worker.join();a.cancel=false;a.session.clear();busy(true);set(STATUS,L"Discovering files...");
    a.timing = RunProgress{};
    set(TIMING, a.timing.display());
    SetTimer(a.w, timing_timer, 1000, nullptr);
    SendMessageW(a.c.at(PROGRESS),PBM_SETRANGE32,0,100);SendMessageW(a.c.at(PROGRESS),PBM_SETPOS,0,0);a.worker=std::thread([o](){execute(o,a.cancel,[](Event e){auto ev=std::make_unique<Event>(std::move(e));if(PostMessageW(a.w,event_message,0,reinterpret_cast<LPARAM>(ev.get())))ev.release();});});}catch(const std::exception& e){KillTimer(a.w,timing_timer);set(TIMING,L"");busy(false);MessageBoxW(a.w,wtext(e.what()).c_str(),L"Error",MB_OK|MB_ICONERROR);}}
LRESULT CALLBACK wndproc(HWND w,UINT msg,WPARAM wp,LPARAM lp){switch(msg){case WM_CREATE:{a.w=w;label(L"VIDEO RECOVERY TOOLKIT 2.0 - Native C++ preview | Original files are not modified");for(auto s:{L"Source",L"Output folder",L"FFmpeg folder",L"Untrunc (optional)",L"Reference (optional)"})label(s);label(L"Scan mode");label(L"Workers");label(L"Repair validation");for(int id:{SOURCE,OUTPUT,FFDIR,UNTRUNC,REFERENCE})control(id,L"EDIT",L"",WS_TABSTOP|ES_AUTOHSCROLL,WS_EX_CLIENTEDGE);button(SRC_FOLDER,L"Folder...");button(SRC_FILE,L"File...");button(OUT_FOLDER,L"Folder...");button(FF_FOLDER,L"Folder...");button(UN_FILE,L"Executable...");button(REF_FILE,L"File...");combo(MODE,{L"Quick scan",L"Sample scan",L"Packet scan",L"Deep scan"},0);combo(JOBS,{L"1 (HDD)",L"2",L"3",L"4"},0);combo(VALIDATION,{L"Sample (fast; not full)",L"Deep (all frames)"},0);checkbutton(RECURSIVE,L"Include subfolders",false);checkbutton(REPAIR,L"Auto-repair damaged files",true);checkbutton(AUTOREF,L"Find nearby healthy references",true);checkbutton(REENCODE,L"Allow re-encoding",true);checkbutton(GPU,L"Use GPU when available",true);button(START,L"Start scan");button(SELECTED,L"Repair selected");button(STOP,L"Cancel");button(OPEN,L"Open results");control(PROGRESS,PROGRESS_CLASSW,L"",0);control(STATUS,L"STATIC",L"Ready. Quick scan first; use deep scan for full decoding.",SS_LEFT);control(TIMING,L"STATIC",L"",SS_LEFT);auto list=control(RESULTS,WC_LISTVIEWW,L"",LVS_REPORT|LVS_SINGLESEL|LVS_SHOWSELALWAYS|WS_TABSTOP,WS_EX_CLIENTEDGE);ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT|LVS_EX_GRIDLINES|LVS_EX_DOUBLEBUFFER);for (int i = 0; i < column_count; ++i) {
        std::wstring title = result_columns[i].first;
        LVCOLUMNW column{};
        column.mask = LVCF_TEXT | LVCF_WIDTH;
        column.pszText = title.data();
        column.cx = result_columns[i].second;
        ListView_InsertColumn(list, i, &column);
    }
    for(int id:{SOURCE,OUTPUT,FFDIR,UNTRUNC,REFERENCE,SRC_FOLDER,SRC_FILE,OUT_FOLDER,FF_FOLDER,UN_FILE,REF_FILE,MODE,JOBS,RECURSIVE,REPAIR,AUTOREF,REENCODE,VALIDATION,GPU,START})a.locked.push_back(a.c.at(id));busy(false);PWSTR p=nullptr;if(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Videos,0,nullptr,&p))){source_changed(p);CoTaskMemFree(p);}auto ff=find_tool("ffmpeg");if(!ff.empty())set(FFDIR,ff.parent_path().wstring());auto un=find_tool("untrunc");if(!un.empty())set(UNTRUNC,un.wstring());return 0;}
    case WM_NOTIFY: {
        const auto* notification = reinterpret_cast<const NMHDR*>(lp);
        if (notification->idFrom != RESULTS) break;
        if (notification->code == LVN_ITEMCHANGED) {
            const auto* change = reinterpret_cast<const NMLISTVIEW*>(lp);
            if ((change->uOldState ^ change->uNewState) & LVIS_SELECTED) update_repair_button();
        } else if (notification->code == LVN_COLUMNCLICK) {
            sort_by_column(reinterpret_cast<const NMLISTVIEW*>(lp)->iSubItem);
        }
        return 0;
    }
    case WM_TIMER:
        if (wp == sort_timer) {
            sort_results();
            return 0;
        }
        if (wp == timing_timer) {
            if (a.busy) set(TIMING, a.timing.display());
            return 0;
        }
        break;
    case WM_SIZE:if(a.c.count(RESULTS))layout(LOWORD(lp),HIWORD(lp));return 0;
    case WM_GETMINMAXINFO:{auto p=reinterpret_cast<MINMAXINFO*>(lp);p->ptMinTrackSize.x=850;p->ptMinTrackSize.y=550;return 0;}
    case WM_COMMAND:{if(HIWORD(wp)!=BN_CLICKED)break;switch(LOWORD(wp)){case SRC_FOLDER:source_changed(pick_folder());break;case SRC_FILE:source_changed(pick_file());break;case OUT_FOLDER:{auto p=pick_folder();if(!p.empty())set(OUTPUT,p.wstring());break;}case FF_FOLDER:{auto p=pick_folder();if(!p.empty())set(FFDIR,p.wstring());break;}case UN_FILE:{auto p=pick_file(true);if(!p.empty())set(UNTRUNC,p.wstring());break;}case REF_FILE:{auto p=pick_file();if(!p.empty())set(REFERENCE,p.wstring());break;}case START:start(false);break;case SELECTED:start(true);break;case STOP:a.cancel=true;a.timing.finalizing();set(TIMING,a.timing.display());set(STATUS,L"Cancelling; saving available results...");break;case OPEN:if(!a.session.empty())ShellExecuteW(w,L"open",a.session.c_str(),nullptr,nullptr,SW_SHOWNORMAL);else MessageBoxW(w,L"No result folder yet.",L"Results",MB_OK);break;}return 0;}
    case event_message: {
        std::unique_ptr<Event> e(reinterpret_cast<Event*>(lp));
        if (!e) break;
        if (!e->session.empty()) a.session = e->session;
        if (!a.cancel || e->phase == "finishing" || e->phase == "finished") a.timing.update(*e);
        set(TIMING, a.timing.display());
        if (e->phase == "record" || e->phase == "repair" || e->phase == "repair_start") {
            add_row(e->record);
            const auto percentage = e->total ? 100 * e->done / e->total : 0;
            SendMessageW(a.c.at(PROGRESS), PBM_SETPOS, percentage, 0);
            if (!a.cancel)
                set(STATUS, e->phase + " " + std::to_string(e->done) + "/" + std::to_string(e->total) + " | " + e->message);
        } else if (e->phase == "finished") {
            KillTimer(a.w, timing_timer);
            if (a.worker.joinable()) a.worker.join();
            sort_results();
            busy(false);
            set(STATUS, e->message.empty() ? (a.cancel ? L"Cancelled. Reports saved." :
                L"Finished. Select a file to repair or open results for reports.") : wtext(e->message));
            if (a.closing) DestroyWindow(w);
            else if (!e->message.empty()) MessageBoxW(w, wtext(e->message).c_str(), L"Execution error", MB_OK | MB_ICONERROR);
        } else if (!a.cancel || e->phase == "finishing") {
            if (e->phase == "phase" && e->total) SendMessageW(a.c.at(PROGRESS), PBM_SETPOS, 0, 0);
            set(STATUS, e->message);
        }
        return 0;
    }
    case WM_CLOSE:if(a.busy){a.closing=true;a.cancel=true;a.timing.finalizing();set(TIMING,a.timing.display());set(STATUS,L"Stopping active work before closing...");return 0;}DestroyWindow(w);return 0;
    case WM_DESTROY:a.cancel=true;if(a.worker.joinable())a.worker.join();PostQuitMessage(0);return 0;
}return DefWindowProcW(w,msg,wp,lp);}
}
int WINAPI wWinMain(HINSTANCE inst,HINSTANCE,PWSTR,int show){HRESULT hr=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_LISTVIEW_CLASSES|ICC_PROGRESS_CLASS|ICC_STANDARD_CLASSES};InitCommonControlsEx(&controls);WNDCLASSW wc{};wc.lpfnWndProc=wndproc;wc.hInstance=inst;wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.hIcon=LoadIconW(nullptr,IDI_APPLICATION);wc.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_BTNFACE+1);wc.lpszClassName=L"VRTNativeWindow";if(!RegisterClassW(&wc))return 1;auto w=CreateWindowExW(0,wc.lpszClassName,(L"Video Recovery Toolkit " + wtext(version) + L" (C++17)").c_str(),WS_OVERLAPPEDWINDOW,CW_USEDEFAULT,CW_USEDEFAULT,1200,760,nullptr,nullptr,inst,nullptr);if(!w){if(SUCCEEDED(hr))CoUninitialize();return 1;}ShowWindow(w,show);UpdateWindow(w);MSG msg;while(GetMessageW(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessageW(&msg);}if(SUCCEEDED(hr))CoUninitialize();return static_cast<int>(msg.wParam);}
