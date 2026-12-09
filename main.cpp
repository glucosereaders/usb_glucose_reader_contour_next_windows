#include <algorithm>
#include <chrono>
#include <format>
#include <iostream>
#include <vector>
#include <windows.h>
#include <hidsdi.h>
#include <iomanip>
#include <setupapi.h>
#include <sstream>
#include <initguid.h>
#include <devpkey.h>
#include <filesystem>
#include <fstream>
#include <string>

//#include "astm.h"
#include <argh.h>


// ASTM E1381-95 / ANSI X3.4-1986 Control Characters
#define SOH 0x01 // Start of Heading
#define STX 0x02 // Start of Text
#define ETX 0x03 // End of Text
#define EOT 0x04 // End of Transmission
#define ENQ 0x05 // Enquiry
#define ACK 0x06 // Acknowledge
#define DLE 0x10 // Data Link Escape
#define NAK 0x15 // Negative Acknowledge
#define SYN 0x16 // Synchronous Idle
#define ETB 0x17 // End of Transmission Block

// Format Effectors
#define LF  0x0A // Line Feed
#define CR  0x0D // Carriage Return

// Link with required libraries for HID and device setup
#pragma comment(lib, "hid.lib")
#pragma comment(lib, "setupapi.lib")


// Target Device Constants
// TODO: make discoverable or configurable
/**
 * Vendor and Product ID for Contour Next USB device to read from
 */
constexpr USHORT target_vid = 0x1A79U;
constexpr USHORT target_pid = 0x7900U;

bool debug_messages = false;
std::string output_unit = "mmol";
std::string provided_filename = "";

void print_help(const std::string &app_name) {
    std::cout << "Usage: " << app_name << " [OPTION]...\n\
Read measurements from glucose meter device \n\
\n\
  -d, --debug                  display debug messages\n\
  -u, --unit=UNIT              choose output measurement unit. UNIT types are [mmol] (for mmol per liter; default unit) or [mg] (mg per dL)\n\
  -f, --filename=FILENAME                  set output filename. Overrides automatic filename creation.\n\
\n";
}


bool parse_options(const char **argv) {
    argh::parser cmdl({"-u", "--unit", "-d", "--debug", "-f", "--filename"});
    cmdl.parse(argv);

    const std::filesystem::path fullPath = cmdl[0];
    const auto app_name = fullPath.filename().string();

    debug_messages = cmdl[{"d", "debug"}];

    if (debug_messages) {
        std::cout << "Debug mode is on\n";
    }

    if (cmdl[{"h", "help"}]) {
        print_help(app_name);
        return false;
    }


    if (std::string provided_unit = cmdl({"u", "unit"}).str(); !provided_unit.empty()) {
        if (provided_unit == "mmol") {
            if (debug_messages) {
                std::cout << "Provided unit = mmol/L (EU)\n";
            }
            output_unit = provided_unit;
        } else if (provided_unit == "mg") {
            if (debug_messages) {
                std::cout << "Provided unit = mg/dL (US)\n";
            }
            output_unit = provided_unit;
        } else {
            std::cerr << "Invalid value for unit: " << provided_unit << '\n';
            return false;
        }
    }

    if (std::string filename_str = cmdl({"f", "filename"}).str(); !filename_str.empty()) {
        provided_filename = filename_str;
    }

    return true;
}

// Helper function to get the last error as a string
std::string get_last_error_as_string() {
    const DWORD error_message_id = GetLastError();
    if (error_message_id == 0) {
        return "No error";
    }

    LPSTR message_buffer = nullptr;
    const size_t size = FormatMessageA(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, error_message_id, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), reinterpret_cast<LPSTR>(&message_buffer),
        0, nullptr);

    std::string message(message_buffer, size);
    LocalFree(message_buffer);
    return message;
}

// Function to calculate the checksum
char calculate_checksum(const char *frame, const int length) {
    unsigned int sum = 0;
    for (int i = 0; i < length; i++) {
        sum += static_cast<unsigned char>(frame[i]);
    }
    char checksum[3];
    if (debug_messages) {
        std::cout << std::format("Checksum: {:02X}", sum % 256) << std::endl;
    }
    return checksum[0] == '0' ? checksum[1] : checksum[0]; // Simplified for example
}

std::vector<std::string> split(const std::string &s, const char delimiter) {
    std::vector<std::string> tokens;
    std::string token;
    std::stringstream ss(s);
    while (std::getline(ss, token, delimiter)) {
        tokens.emplace_back(token);
    }
    return tokens;
}

std::string string_to_hex_stringstream(const std::string &input) {
    std::stringstream ss;
    ss << std::hex << std::setfill('0');
    for (const unsigned char c: input) {
        // Cast to an unsigned integer type (e.g., uint8_t or int) to avoid
        // potential sign issues with 'char' and to correctly use manipulators.
        ss << std::setw(2) << static_cast<int>(c);
    }
    return ss.str();
}

std::string bytes_to_hex(const std::vector<unsigned char> &bytes) {
    std::stringstream ss;

    // Set output stream to use hexadecimal notation
    ss << std::hex << std::uppercase;

    // Set the fill character to '0'
    ss.fill('0');

    for (const unsigned char b: bytes) {
        // Cast the unsigned char to an int before printing
        // to ensure it's treated as a number, not a character.
        // Set width to 2 characters for each byte (e.g., "0A", "FF")
        ss << std::setw(2) << static_cast<int>(b);
    }

    return ss.str();
}


bool has_enq(std::vector<unsigned char> buffer) {
    constexpr char target = ENQ;

    const auto it = std::ranges::find(buffer, target);

    if (it != buffer.end()) {
        if (debug_messages) {
            std::cout << "'" << target << "' found in the vector." << std::endl;
        }
        return true;
    }

    if (debug_messages) {
        std::cout << "'" << target << "' not found." << std::endl;
    }
    return false;
}

void remove_trailing_zeros(std::vector<unsigned char> &vec) {
    // Find the first element from the end that does not match the value
    size_t new_size = vec.size();
    while (new_size > 0 && vec[new_size - 1] == 0) {
        new_size--;
    }
    // Resize the vector to the new size
    vec.resize(new_size);
}

void remove_cr_lf(std::vector<unsigned char> &vec) {
    // Remove all occurrences of '\r'
    std::erase(vec, '\r');

    // Remove all occurrences of '\n'
    std::erase(vec, '\n');
}

bool vector_contains_substring(std::vector<unsigned char> &vec, const std::string &sub) {
    // std::search finds the first occurrence of the sequence defined by
    // [searchTerm.begin(), searchTerm.end()) within [data.begin(), data.end()).
    const auto it = std::ranges::search(vec, sub).begin();

    // If std::search reaches the end of the data vector without finding the sequence,
    // it returns data.end(). Otherwise, it returns an iterator to the start of the found sequence.
    return it != vec.end();
}

void parse_frame(const std::vector<unsigned char> &buffer) {
    // Strip first 5 bytes
    std::string str(buffer.begin() + 5, buffer.end());

    // Remove special bytes (< 0x21h) from head
    const auto it = std::find_if(str.begin(), str.begin() + 2, [](const unsigned char c) {
        return c >= 0x21;
    });
    str.erase(str.begin(), it);

    // Remove everything from tail if special bytes found (< 0x21h)
    const auto first = std::ranges::find_if(str, [](const unsigned char c) {
        return c < 21;
    });

    if (first != str.end()) {
        str.erase(first, str.end());
    }

    if (debug_messages) {
        std::cout << "Frame: " << str << std::endl; // Output: c++
    }

    //    const unsigned char record_type_id = buffer[4];
    //    if (record_type_id != 'H') {
    //        std::cerr << "Invalid record type." << std::endl;
    //      return;
    //    }

    // unsigned char fieldDelimiter = buffer[5];
    // unsigned char repeatDelimiter = buffer[6];
    // unsigned char componentDelimiter = buffer[7];
    // unsigned char escapeCharacter = buffer[8];
    //
    // std::cout << "Field delimiter: " << fieldDelimiter << std::endl;
    // std::cout << "Repeat delimiter: " << repeatDelimiter << std::endl;
    // std::cout << "Component delimiter: " << componentDelimiter << std::endl;
    // std::cout << "Escape character: " << escapeCharacter << std::endl;;
}


bool write_frame(const void *device_handle, const std::vector<unsigned char> &frame) {
    OVERLAPPED os_write = {0};
    // ZeroMemory(&osWrite, sizeof(OVERLAPPED));

    //  osWrite.Offset = 0;
    //  osWrite.OffsetHigh = 0;

    // Create a manual-reset event for the OVERLAPPED structure
    os_write.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (os_write.hEvent == nullptr) {
        // Error creating event
        std::cerr << "writeFrame(): CreateEvent failed with error = " << GetLastError() << std::endl;
        return false;
    }

    //std::cout << "Sending: " << bytes_to_hex(frame) << std::endl;
    //std::cout << "Sending " << frame.size() << " bytes." << std::endl;

    DWORD bytes_written = 0;

    BOOL write_result = WriteFile(const_cast<HANDLE>(device_handle), frame.data(), frame.size(), &bytes_written,
                                  &os_write);

    if (write_result == FALSE) {
        const DWORD error = GetLastError();

        if (error == ERROR_IO_PENDING) {
            //std::cout << "Waiting for completion." << std::endl;

            if (GetOverlappedResult(const_cast<HANDLE>(device_handle), &os_write, &bytes_written, TRUE)) {
                //std::cout << "Wrote " << bytes_written << " bytes synchronously." << std::endl;
                write_result = TRUE;
            } else {
                std::cerr << "GetOverlappedResult failed with error = " << GetLastError() << std::endl;
                write_result = FALSE;
            }
        } else {
            std::cerr << "Failed to write to device. Error = " << error << std::endl;
            write_result = FALSE;
        }
    } else {
        //std::cout << "WriteFile completed immediately. Bytes written: " << bytes_written << std::endl;

        if (GetOverlappedResult(const_cast<HANDLE>(device_handle), &os_write, &bytes_written, TRUE)) {
            //std::cout << "Wrote " << bytes_written << " bytes synchronously." << std::endl;
            write_result = TRUE;
        } else {
            std::cerr << "Error: " << GetLastError() << std::endl;
            write_result = FALSE;
        }
    }

    CloseHandle(os_write.hEvent);

    return write_result;
}


void print_buffer(const std::vector<unsigned char> &read_buffer) {
    std::cout << "Bytes: ";

    for (const unsigned char next_char: read_buffer) {
        std::cout << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(next_char) << " ";
    }

    std::cout << std::dec << std::endl;
}

bool read_input_report(const void *device_handle, std::vector<std::string> &records_read,
                       unsigned int input_report_length) {
    std::vector<unsigned char> read_buffer(input_report_length);
    std::vector<unsigned char> frame_buffer;

    // Set up overlapped event
    OVERLAPPED overlapped = {0};

    overlapped.hEvent = CreateEvent(nullptr, TRUE, FALSE, nullptr);

    if (overlapped.hEvent == nullptr) {
        std::cerr << std::format("CreateEvent failed. Error = {}", GetLastError()) << std::endl;
        return false;
    }

    //std::cout << "Starting asynchronous read loop..." << std::endl;

    // int iteration = 1;

    while (true) {
        DWORD bytes_read = 0;

        // Initiate the asynchronous read
        const BOOL success = ReadFile(const_cast<HANDLE>(device_handle), read_buffer.data(), input_report_length,
                                      &bytes_read,
                                      &overlapped);

        //std::cout << "iteration: " << iteration++ << std::endl;
        //std::cout << "bytes read: " << bytes_read << std::endl;

        if (success == FALSE) {
            DWORD error = GetLastError();

            if (error != ERROR_IO_PENDING) {
                std::cerr << std::format("Reading failed. Error = {}", error) << " : " << error << std::endl;
                return EXIT_FAILURE; // Exit on critical error
            }

            // Wait for the I/O operation to complete
            //std::cout << "Waiting for I/O operation..." << std::endl;

            const DWORD wait_result = WaitForSingleObject(overlapped.hEvent, 2000); // 5-second timeout

            if (wait_result == WAIT_OBJECT_0) {
                // Operation completed, get the result
                if (GetOverlappedResult(const_cast<HANDLE>(device_handle), &overlapped, &bytes_read, FALSE)) {
                    //std::cout << "Async read completed. Bytes read: " << bytes_read << std::endl;
                    //std::cout << "Read buffer size: " << read_buffer.size() << std::endl;
                } else {
                    std::cerr << "GetOverlappedResult failed. Error = " << GetLastError() << std::endl;
                    return EXIT_FAILURE;
                }
            } else {
                std::cerr << "WaitForSingleObject failed. Error = " << GetLastError() << std::endl;
            }
        } else {
            // Read completed immediately
            //std::cout << "[Packet " << iteration << "] Data read immediately: ";
            if (GetOverlappedResult(const_cast<HANDLE>(device_handle), &overlapped, &bytes_read, TRUE)) {
                //std::cout << "Sync read operation completed. Bytes read: " << bytes_read << std::endl;
            } else {
                //std::cerr << "Sync read operation not completed. Bytes read: " << bytes_read << ". Error = " << GetLastError() << std::endl;
                return EXIT_FAILURE;
            }
            //std::cout << "Read buffer size: " << read_buffer.size() << std::endl;
        }

        //print_buffer(read_buffer);
        //parse_frame(read_buffer);

        if (read_buffer[5] == 0x04 && read_buffer[6] == 0x02 && read_buffer[7] == 0x31 && read_buffer[8] == 0x48) {
            // Found initial header record
            // Expecting more frames
            frame_buffer.insert(frame_buffer.end(), read_buffer.begin() + 7, read_buffer.end());
        } else if (read_buffer[5] != 0x02) {
            // Found next frame
            // Add to frame_buffer
            // check for end of record and strip it if found
            std::string terminator{0x0d, 0x0a, 0x05};
            if (vector_contains_substring(read_buffer, terminator)) {
                auto it = std::ranges::find(read_buffer, 0x0d);
                frame_buffer.insert(frame_buffer.end(), read_buffer.begin() + 5, it);
                // append to records and return
                records_read.emplace_back(frame_buffer.begin(), frame_buffer.end());
                frame_buffer.clear();
                break;
            }
            std::string newline{0x0d, 0x0a};
            if (vector_contains_substring(read_buffer, newline)) {
                auto it = std::ranges::find(read_buffer, 0x0d);
                frame_buffer.insert(frame_buffer.end(), read_buffer.begin() + 5, it);
                // append to records and continue
                records_read.emplace_back(frame_buffer.begin(), frame_buffer.end());
                frame_buffer.clear();
                continue;
            }
            frame_buffer.insert(frame_buffer.end(), read_buffer.begin() + 5, read_buffer.end());
        } else if (read_buffer[5] == 0x02) {
            if (read_buffer[7] == 0x48) {
                // new header record (second time)
                // Expecting more frames
                frame_buffer.insert(frame_buffer.end(), read_buffer.begin() + 6, read_buffer.end());
                continue;
            }
            if (read_buffer[7] == 0x50) {
                // found patient record
                std::string newline{0x0d, 0x0a};
                if (vector_contains_substring(read_buffer, newline)) {
                    auto it = std::ranges::find(read_buffer, 0x0d);
                    frame_buffer.insert(frame_buffer.end(), read_buffer.begin() + 6, it);
                    // append to records and return
                    records_read.emplace_back(frame_buffer.begin(), frame_buffer.end());
                    frame_buffer.clear();
                    break;
                }
                std::cerr << "Invalid data" << std::endl;
            }
            if (read_buffer[7] == 0x52) {
                // found measurement record
                std::string cr_lf{0x0d, 0x0a};
                std::string end_chars{0x0d, 0x17};
                if (vector_contains_substring(read_buffer, cr_lf)) {
                    // todo: optimise
                    std::vector<unsigned char>::iterator it;
                    if (vector_contains_substring(read_buffer, end_chars)) {
                        it = std::ranges::search(read_buffer, end_chars).begin();
                    } else {
                        it = std::ranges::search(read_buffer, cr_lf).begin();
                    }
                    frame_buffer.insert(frame_buffer.end(), read_buffer.begin() + 6, it);
                    // add to record and return
                    records_read.emplace_back(frame_buffer.begin(), frame_buffer.end());
                    frame_buffer.clear();
                    break;
                }
                std::cerr << "Invalid data" << std::endl;
            }
            if (read_buffer[7] == 0x4C) {
                // found termination record
                std::string end_chars{0x0d, 0x03};
                if (vector_contains_substring(read_buffer, end_chars)) {
                    auto it = std::ranges::search(read_buffer, end_chars).begin();
                    frame_buffer.insert(frame_buffer.end(), read_buffer.begin() + 6, it);
                    // add to record and return
                    records_read.emplace_back(frame_buffer.begin(), frame_buffer.end());
                    frame_buffer.clear();
                    break;
                }
                std::cerr << "Invalid data" << std::endl;
            }
        }

        //std::cout << "Received so far: " << bytes_to_hex(frame_buffer) << std::endl;

        // Reset the event for the next operation
        ResetEvent(overlapped.hEvent);
        // Reset internal members of OVERLAPPED (Offset/OffsetHigh) usually 0 for HID streams
        overlapped.Internal = 0;
        overlapped.InternalHigh = 0;
    }

    //std::cout << "Cleaning up i/o..." << std::endl;

    // 9. Clean exit
    CancelIo(const_cast<HANDLE>(device_handle));
    CloseHandle(overlapped.hEvent);
    // CloseHandle(deviceHandle);
    //std::cout << "Done." << std::endl;

    return true;
}


bool send_command(const void *device_handle, const unsigned char command_char, const unsigned int length) {
    //std::cout << "Sending " << command_char << " command" << std::endl;

    std::vector<unsigned char> command_buffer(length, 0);
    command_buffer[4] = 0x01;
    command_buffer[5] = command_char;

    return write_frame(device_handle, command_buffer);
}


bool print_device_information(const void *device_handle, const HIDP_CAPS &capabilities) {
    std::cout << "Device information:" << std::endl;

    // Get attributes
    HIDD_ATTRIBUTES attributes;
    attributes.Size = sizeof(attributes);
    const BOOLEAN got_attributes = HidD_GetAttributes(const_cast<HANDLE>(device_handle), &attributes);

    if (got_attributes == FALSE) {
        std::cerr << "Error getting attributes." << std::endl;
        std::cerr << "Last error: " << GetLastError() << std::endl;
        return false;
    }

    std::cout << "Attribute - Vendor ID: " << attributes.VendorID << std::endl;
    std::cout << "Attribute - Product ID: " << attributes.ProductID << std::endl;
    std::cout << "Attribute - Version number: " << attributes.VersionNumber << std::endl;
    std::cout << "Attribute - Size: " << attributes.Size << std::endl;


    constexpr ULONG indexed_string_length = 256;
    wchar_t indexed_string[indexed_string_length];

    if (!HidD_GetIndexedString(const_cast<HANDLE>(device_handle), 1, &indexed_string, indexed_string_length)) {
        std::cerr << "Error getting indexed string." << std::endl;
        std::cerr << "Last error: " << GetLastError() << std::endl;
        return false;
    }
    std::wcout << "Indexed string (1): " << indexed_string << std::endl;

    if (!HidD_GetIndexedString(const_cast<HANDLE>(device_handle), 2, &indexed_string, indexed_string_length)) {
        std::cerr << "Error getting indexed string." << std::endl;
        std::cerr << "Last error: " << GetLastError() << std::endl;
        return false;
    }
    std::wcout << "Indexed string (2): " << indexed_string << std::endl;

    if (!HidD_GetIndexedString(const_cast<HANDLE>(device_handle), 3, &indexed_string, indexed_string_length)) {
        std::cerr << "Error getting indexed string." << std::endl;
        std::cerr << "Last error: " << GetLastError() << std::endl;
        return false;
    }
    std::wcout << "Indexed string (3): " << indexed_string << std::endl;

    if (!HidD_GetIndexedString(const_cast<HANDLE>(device_handle), 4, &indexed_string, indexed_string_length)) {
        std::cerr << "Error getting indexed string." << std::endl;
        std::cerr << "Last error: " << GetLastError() << std::endl;
        return false;
    }
    std::wcout << "Indexed string (4): " << indexed_string << std::endl;

    if (!HidD_GetIndexedString(const_cast<HANDLE>(device_handle), 5, &indexed_string, indexed_string_length)) {
        std::cerr << "Error getting indexed string." << std::endl;
        std::cerr << "Last error: " << GetLastError() << std::endl;
        return false;
    }
    std::wcout << "Indexed string (5): " << indexed_string << std::endl;


    if (capabilities.NumberFeatureValueCaps > 0 || capabilities.FeatureReportByteLength > 0) {
        const ULONG buffer_length = capabilities.FeatureReportByteLength + 1;
        auto report_buffer = static_cast<PCHAR>(malloc(buffer_length));
        memset(report_buffer, 0x00, buffer_length);
        report_buffer[0] = 1;

        if (HidD_GetFeature(const_cast<HANDLE>(device_handle), &report_buffer, buffer_length) != FALSE) {
            std::cout << "Feature report retrieved" << std::endl;
            // todo: print feature report
        } else {
            std::cerr << "Feature report not retrieved" << std::endl;
            return false;
        }
        free(report_buffer);
    }

    return true;
}

std::string create_file_name() {
    const auto now = std::chrono::system_clock::now();
    const auto today = std::chrono::floor<std::chrono::days>(now);
    const std::chrono::year_month_day ymd{today};
    const auto year = static_cast<int>(ymd.year());
    const auto month = static_cast<unsigned>(ymd.month());
    const auto day = static_cast<unsigned>(ymd.day());

    std::ostringstream oss;
    oss << "glucose_data_" << year << "-" << month << "-" << day << ".csv";

    return oss.str();
}

bool delete_file(const std::string &file_name) {
    try {
        // Attempt to remove the file
        if (std::filesystem::remove(file_name)) {
            if (debug_messages) {
                std::cout << "File '" << file_name << "' deleted successfully." << std::endl;
            }
        } else {
            if (debug_messages) {
                std::cout << "File '" << file_name << "' not found or could not be deleted." << std::endl;
            }
        }
    } catch (const std::filesystem::filesystem_error &ex) {
        // Catch potential exceptions, such as permission issues
        std::cerr << "Filesystem error: " << ex.what() << std::endl;
        return false;
    }
    return true;
}

int main(int argc, const char *argv[]) {

    if (!parse_options(argv)) {
        return EXIT_FAILURE;
    }


    // Find the HID device path
    GUID hid_guid;
    HidD_GetHidGuid(&hid_guid); // GUID for HID class

    // Get device information set for all present HIDs
    HDEVINFO dev_info_set = SetupDiGetClassDevsW(&hid_guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);

    if (dev_info_set == INVALID_HANDLE_VALUE) {
        std::cerr << "Error getting device info set." << std::endl;
        return EXIT_FAILURE;
    }

    SP_DEVICE_INTERFACE_DATA dev_interface_data;
    dev_interface_data.cbSize = sizeof(SP_DEVICE_INTERFACE_DATA);
    DWORD device_index = 0;
    auto device_handle = INVALID_HANDLE_VALUE;

    // Find the device
    // Enumerate the device interfaces that are contained in the device information set
    BOOL device_enumeration_succeeded = FALSE;
    while ((device_enumeration_succeeded = SetupDiEnumDeviceInterfaces(dev_info_set, nullptr, &hid_guid, device_index++,
                                                                       &dev_interface_data)) != FALSE) {
        DWORD required_size = 0;

        // Get details for device interface of current device
        // Call once first to get required size
        BOOL got_required_size = SetupDiGetDeviceInterfaceDetailW(dev_info_set, &dev_interface_data, nullptr, 0,
                                                                  &required_size, nullptr);

        // Check call succeeded
        if ((got_required_size != FALSE && GetLastError() != ERROR_INSUFFICIENT_BUFFER) || required_size == 0) {
            std::cerr << "SetupDiGetDeviceInterfaceDetailW failed with error: " << GetLastError() << std::endl;
            return EXIT_FAILURE;
        }

        // Initialise data structure for device interface details
        auto dev_interface_detail_data = static_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W *>(malloc(required_size));
        dev_interface_detail_data->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);

        // Initialise data structure for device information details
        SP_DEVINFO_DATA device_info_data;
        device_info_data.cbSize = sizeof(SP_DEVINFO_DATA);

        // Get details for device interface of current device
        // Call second time to get details
        BOOL got_details = SetupDiGetDeviceInterfaceDetailW(dev_info_set, &dev_interface_data,
                                                            dev_interface_detail_data,
                                                            required_size, nullptr, &device_info_data);

        if (got_details == FALSE) {
            std::cerr << "SetupDiGetDeviceInterfaceDetailW failed with error: " << GetLastError() << std::endl;
            return EXIT_FAILURE;
        }


        // Get hardware properties to find device based on vendor id and product id
        DEVPROPTYPE prop_type;
        DWORD property_buffer_size = 0;

        // Find property buffer size
        BOOL got_property = SetupDiGetDevicePropertyW(dev_info_set, &device_info_data, &DEVPKEY_Device_HardwareIds,
                                                      &prop_type, nullptr, 0, &property_buffer_size, 0);

        if (got_property != FALSE && GetLastError() != ERROR_INSUFFICIENT_BUFFER) {
            std::cerr << "SetupDiGetDevicePropertyW failed to retrieve required property buffer size";
            return EXIT_FAILURE;
        }


        std::vector<wchar_t> property_buffer(property_buffer_size / sizeof(wchar_t));

        // Read device properties
        got_property = SetupDiGetDevicePropertyW(dev_info_set, &device_info_data, &DEVPKEY_Device_HardwareIds,
                                                 &prop_type, reinterpret_cast<PBYTE>(property_buffer.data()),
                                                 property_buffer_size, &property_buffer_size, 0);

        if (got_property == FALSE) {
            std::cerr << "SetupDiGetDevicePropertyW failed to retrieve properties" << ". Error = " << GetLastError() <<
                    std::endl;
            return EXIT_FAILURE;
        }

        // Convert to wstring
        std::wstring property_value(property_buffer.data(), property_buffer_size / sizeof(wchar_t));
        //std::wcout << L"Property Value: " << propertyValue << std::endl;


        // Extract VID and PID from the string "HID\VID_XXXX&PID_XXXX"
        std::wstring::size_type vid_pos = property_value.find(L"VID_");
        std::wstring::size_type pid_pos = property_value.find(L"PID_");

        if (vid_pos != std::wstring::npos && pid_pos != std::wstring::npos) {
            std::wstring vid = property_value.substr(vid_pos + 4, 4);
            std::wstring pid = property_value.substr(pid_pos + 4, 4);
            //std::wcout << L"Device " << device_index << L": VID=" << vid << L" PID=" << pid << std::endl;
            unsigned long parsed_vid_ul = std::stoul(vid, nullptr, 16);
            unsigned long parsed_pid_ul = std::stoul(pid, nullptr, 16);

            auto vid_as_ushort = static_cast<unsigned short>(parsed_vid_ul);
            auto pid_as_ushort = static_cast<unsigned short>(parsed_pid_ul);

            if (vid_as_ushort != target_vid && pid_as_ushort != target_pid) {
                // std::cout << "Skipping device" << std::endl;
            } else {
                // std::cout << "Found device with vendor id amd product id match" << std::endl;

                // Create device file for read and write in overlapped mode
                device_handle = CreateFile(dev_interface_detail_data->DevicePath, GENERIC_READ | GENERIC_WRITE,
                                           FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                           FILE_FLAG_OVERLAPPED, nullptr);

                // check attributes for vendor id and product id
                // todo: remove
                if (device_handle != INVALID_HANDLE_VALUE) {
                    HIDD_ATTRIBUTES attributes;
                    attributes.Size = sizeof(HIDD_ATTRIBUTES);

                    if (HidD_GetAttributes(device_handle, &attributes) && attributes.VendorID == target_vid &&
                        attributes.
                        ProductID == target_pid) {
                        // TODO: Redundant ?
                        free(dev_interface_detail_data);
                        // std::cout << "Device vendor id amd product id attribute match ok" << std::endl;
                        break;
                    }
                    std::cerr <<
                            "Device vendor id and product id attributes don't match property values and expected ids";
                    return EXIT_FAILURE;
                }
                std::wcerr << "Failed to create device file for device path: " << dev_interface_detail_data->DevicePath
                        << std::endl;
                return EXIT_FAILURE;
            }
        }

        free(dev_interface_detail_data);
    }

    // Check enumeration completed as expected
    DWORD last_error;
    if (device_enumeration_succeeded == FALSE && (last_error = GetLastError()) != ERROR_NO_MORE_ITEMS) {
        std::cerr << "Device enumeration problem. Error: " << last_error << std::endl;
        return EXIT_FAILURE;
    }

    // Cleanup
    SetupDiDestroyDeviceInfoList(dev_info_set);

    // TODO: Destroy driver info list??


    if (device_handle == INVALID_HANDLE_VALUE) {
        std::cerr << "Unable to find or open device. Ensure it is plugged in." << std::endl;
        return EXIT_FAILURE;
    }
    std::cout << "Successfully connected to Contour Next device." << std::endl;


    // TODO: unnecessary?
    // TODO: find out how to reset communications with device at startup
    // Flush unread input reports
    BOOLEAN flush_success = HidD_FlushQueue(device_handle);
    if (flush_success == FALSE) {
        printf("Failed to purge HID input queue. Error code: %lu\n", GetLastError());
    }


    // Get capabilities
    PHIDP_PREPARSED_DATA preparsed_data;
    if (!HidD_GetPreparsedData(device_handle, &preparsed_data)) {
        std::cerr << "Error getting preparsed data." << std::endl;
        CloseHandle(device_handle);
        return EXIT_FAILURE;
    }
    HIDP_CAPS caps;
    (void) HidP_GetCaps(preparsed_data, &caps);

    // TODO: print capabilities?

    // todo: try HidP_GetValueCaps for input and output reports, try HidP_GetData or HidP_GetUsageValue

    // Print device information
    //    if (!print_device_information(device_handle, caps)) {
    //        return EXIT_FAILURE;
    //    }


    // Let's go

    // Send X
    if (!send_command(device_handle, 'X', caps.OutputReportByteLength)) {
        return EXIT_FAILURE;
    }

    // Send ACK
    if (!send_command(device_handle, ACK, caps.OutputReportByteLength)) {
        return EXIT_FAILURE;
    }


    // read response (header)
    std::vector<std::string> header_record;

    bool read = read_input_report(device_handle, header_record, caps.InputReportByteLength);
    if (!read) {
        std::cerr << "Error reading frame." << std::endl;
        return EXIT_FAILURE;
    }

    std::string header = header_record[0];
    //std::cout << "Read: " << string_to_hex_stringstream(header) << std::endl;
    //std::cout << "Read " << header.size() << " bytes." << std::endl;


    if (header[1] != 'H') {
        std::cerr << "Couldn't find header" << std::endl;
        return EXIT_FAILURE;
    }

    if (debug_messages) {
        std::cout << "Found header record" << std::endl;
        std::cout << "Record: " << header << std::endl;
    }

    std::vector<std::string> header_tokens = split(header, '|');
    // for (const auto& token : header_tokens) {
    //     std::cout << "Found token: " << token << std::endl;
    // }
    unsigned int measurements_on_device = std::stoul(header_tokens[6]);


    if (measurements_on_device == 0) {
        std::cout << "No measurements found on device" << std::endl;
        return EXIT_FAILURE;
    }

    // Send ACK
    if (!send_command(device_handle, ACK, caps.OutputReportByteLength)) {
        exit(-1);
    }


    // Read response
    std::vector<std::string> next_records;

    read = read_input_report(device_handle, next_records, caps.InputReportByteLength);
    if (!read) {
        std::cerr << "Error reading frame." << std::endl;
        return EXIT_FAILURE;
    }

    header = next_records[0];

    if (header[1] != 'H') {
        std::cerr << "Expected header record" << std::endl;

        return EXIT_FAILURE;
    }

    if (debug_messages) {
        std::cout << "Header record:" << std::endl;
        //std::cout << "Read: " << string_to_hex_stringstream(header) << std::endl;
        //std::cout << "Read " << header.size() << " bytes." << std::endl;
        std::cout << "Record: " << header << std::endl;
    }
    std::string patient = next_records[1];

    if (patient[1] != 'P') {
        std::cerr << "Expected patient record" << std::endl;
        return EXIT_FAILURE;
    }

    if (debug_messages) {
        std::cout << "Patient record :" << std::endl;
        //std::cout << "Read: " << string_to_hex_stringstream(patient) << std::endl;
        //std::cout << "Read " << patient.size() << " bytes." << std::endl;
        std::cout << "Record: " << patient << std::endl;
    }

    // Send ACK
    if (!send_command(device_handle, ACK, caps.OutputReportByteLength)) {
        return EXIT_FAILURE;
    }

    std::cout << "Reading " << measurements_on_device << " measurements" << std::endl;

    std::string file_name = create_file_name();

    // Delete file

    if (!delete_file(file_name)) {
        return EXIT_FAILURE;
    };

    // Create and open file
    std::ofstream output_file(file_name);

    if (!output_file.is_open()) {
        std::cerr << "Error opening file: " << file_name << std::endl;
        return EXIT_FAILURE;
    }

    output_file << "date_time,mmol_l,meal_ctx" << std::endl;

    // Read measurements
    for (unsigned int i = 0; i < measurements_on_device; i++) {
        std::vector<std::string> measurement_record;

        read = read_input_report(device_handle, measurement_record, caps.InputReportByteLength);
        if (!read) {
            std::cerr << "Error reading frame." << std::endl;
            return EXIT_FAILURE;
        }

        std::string measurement = measurement_record[0];
        //std::cout << "Measurement record - " << std::endl;
        //std::cout << "Read: " << string_to_hex_stringstream(measurement) << std::endl;
        //std::cout << "Read " << measurement.size() << " bytes." << std::endl;
        if (debug_messages) {
            std::cout << "Record: " << measurement << std::endl;
        }

        if (measurement[1] != 'R') {
            std::cerr << "Couldn't find measurement" << std::endl;
            return EXIT_FAILURE;
        }

        // todo: extract data

        std::vector<std::string> measurement_tokens = split(measurement, '|');

        // write to file
        // Format: yyyy-MM-dd HH:mm:ss
        std::stringstream timestamp;
        timestamp << measurement_tokens[8][0] << measurement_tokens[8][1] << measurement_tokens[8][2] <<
                measurement_tokens[8][3] << "-";
        timestamp << measurement_tokens[8][4] << measurement_tokens[8][5] << "-";
        timestamp << measurement_tokens[8][6] << measurement_tokens[8][7] << " ";
        timestamp << measurement_tokens[8][8] << measurement_tokens[8][9] << ":";
        timestamp << measurement_tokens[8][10] << measurement_tokens[8][11] << ":";
        timestamp << measurement_tokens[8][12] << measurement_tokens[8][13];

        std::stringstream meal_ctx;
        if (measurement_tokens[6][1] == '/') {
            std::string val;
            switch (measurement_tokens[6][0]) {
                case 'B': {
                    val = "Preprandial";
                    break;
                }
                case 'A': {
                    val = "Postprandial";
                    break;
                }
                case 'F': {
                    val = "Fasting";
                    break;
                }
                default: {
                    val = "Unknown";
                    break;
                }
            }
            meal_ctx << "," << val;
        }
        output_file << timestamp.str() << "," << measurement_tokens[3] << meal_ctx.str() << std::endl;

        // Send ACK
        if (!send_command(device_handle, ACK, caps.OutputReportByteLength)) {
            return EXIT_FAILURE;
        }
    }

    // TODO: check that close succeeded?
    output_file.close();

    // TODO: delete file on errors or incomplete read?


    // Read response
    std::vector<std::string> last_record;

    read = read_input_report(device_handle, last_record, caps.InputReportByteLength);
    if (!read) {
        std::cerr << "Error reading frame." << std::endl;
        return EXIT_FAILURE;
    }

    const std::string &termination = last_record[0];
    //std::cout << "Read: " << string_to_hex_stringstream(termination) << std::endl;
    //std::cout << "Read " << termination.size() << " bytes." << std::endl;

    if (termination[1] != 'L') {
        std::cerr << "Expected termination record" << std::endl;
        return EXIT_FAILURE;
    }

    if (debug_messages) {
        std::cout << "Termination record:" << std::endl;
        std::cout << "Record: " << termination << std::endl;
    }

    // Send ACK
    if (!send_command(device_handle, ACK, caps.OutputReportByteLength)) {
        return EXIT_FAILURE;
    }


    // Send EOT command

    // Cleanup
    HidD_FreePreparsedData(preparsed_data);
    CloseHandle(device_handle);
    std::cout << "Connection closed." << std::endl;
    return 0;
}
