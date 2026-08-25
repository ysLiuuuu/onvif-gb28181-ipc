#include "GB28181Xml.hpp"

#include "tinyxml2.h"

namespace gb28181::xml {
namespace {

using tinyxml2::XMLDocument;
using tinyxml2::XMLNode;

std::string element_text(const XMLNode* parent, const char* name) {
    if (!parent)
        return {};
    const auto* element = parent->FirstChildElement(name);
    const char* text = element ? element->GetText() : nullptr;
    return text ? text : "";
}

void append_text(XMLDocument& document, XMLNode* parent, const char* name,
                 const std::string& value) {
    auto* element = document.NewElement(name);
    element->SetText(value.c_str());
    parent->InsertEndChild(element);
}

void add_declaration(XMLDocument& document, const char* encoding = nullptr) {
    if (!encoding) {
        document.InsertFirstChild(document.NewDeclaration());
        return;
    }
    const std::string declaration =
        std::string("xml version=\"1.0\" encoding=\"") + encoding + "\"";
    document.InsertFirstChild(document.NewDeclaration(declaration.c_str()));
}

std::string serialize(XMLDocument& document) {
    tinyxml2::XMLPrinter printer;
    document.Print(&printer);
    return {printer.CStr(), printer.CStrSize() - 1};
}

} // namespace

bool parse_command(const std::string& body, std::string& command, std::string& sn) {
    XMLDocument document;
    if (document.Parse(body.data(), body.size()) != tinyxml2::XML_SUCCESS)
        return false;

    const XMLNode* root = document.RootElement();
    command = element_text(root, "CmdType");
    sn = element_text(root, "SN");
    return !command.empty();
}

std::string make_keepalive(uint32_t sequence, const GB28181Config& config) {
    XMLDocument document;
    add_declaration(document);
    auto* notify = document.NewElement("Notify");
    document.InsertEndChild(notify);
    append_text(document, notify, "CmdType", "Keepalive");
    append_text(document, notify, "SN", std::to_string(sequence));
    append_text(document, notify, "DeviceID", config.device_id);
    append_text(document, notify, "Status", "OK");
    return serialize(document);
}

std::string make_catalog(const std::string& sn, const GB28181Config& config) {
    XMLDocument document;
    add_declaration(document, "GB2312");
    auto* response = document.NewElement("Response");
    document.InsertEndChild(response);
    append_text(document, response, "CmdType", "Catalog");
    append_text(document, response, "SN", sn);
    append_text(document, response, "DeviceID", config.device_id);
    append_text(document, response, "SumNum", "1");

    auto* device_list = document.NewElement("DeviceList");
    device_list->SetAttribute("Num", 1);
    auto* item = document.NewElement("Item");
    append_text(document, item, "DeviceID", config.channel_id);
    append_text(document, item, "Name", config.device_name);
    append_text(document, item, "Manufacturer", config.manufacturer);
    append_text(document, item, "Model", config.model);
    append_text(document, item, "Owner", "Owner");
    append_text(document, item, "CivilCode", config.domain);
    append_text(document, item, "Address", config.local_ip);
    append_text(document, item, "Parental", "0");
    append_text(document, item, "SafetyWay", "0");
    append_text(document, item, "RegisterWay", "1");
    append_text(document, item, "Secrecy", "0");
    append_text(document, item, "Status", "ON");
    device_list->InsertEndChild(item);
    response->InsertEndChild(device_list);
    return serialize(document);
}

std::string make_device_info(const std::string& sn, const GB28181Config& config) {
    XMLDocument document;
    add_declaration(document);
    auto* response = document.NewElement("Response");
    document.InsertEndChild(response);
    append_text(document, response, "CmdType", "DeviceInfo");
    append_text(document, response, "SN", sn);
    append_text(document, response, "DeviceID", config.device_id);
    append_text(document, response, "Result", "OK");
    append_text(document, response, "DeviceName", config.device_name);
    append_text(document, response, "Manufacturer", config.manufacturer);
    append_text(document, response, "Model", config.model);
    append_text(document, response, "Firmware", "1.0.0");
    append_text(document, response, "Channel", "1");
    return serialize(document);
}

std::string make_device_status(const std::string& sn, const GB28181Config& config) {
    XMLDocument document;
    add_declaration(document);
    auto* response = document.NewElement("Response");
    document.InsertEndChild(response);
    append_text(document, response, "CmdType", "DeviceStatus");
    append_text(document, response, "SN", sn);
    append_text(document, response, "DeviceID", config.device_id);
    append_text(document, response, "Result", "OK");
    append_text(document, response, "Online", "ONLINE");
    append_text(document, response, "Status", "OK");
    append_text(document, response, "Encode", "ON");
    append_text(document, response, "Record", "OFF");
    return serialize(document);
}

} // namespace gb28181::xml
