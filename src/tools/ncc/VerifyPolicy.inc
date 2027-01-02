//Verification --policy file: the XML reader (policy schema,
//target/example rows). Textual part of VerifyCommand.cpp,
//inside its anonymous namespace, right after the check structs.
string Required(const tinyxml2::XMLElement& node, const char* key)
{
    const char* value = node.Attribute(key);
    if (!value || !*value) throw std::runtime_error(string("missing policy attribute: ") + key);
    return value;
}

void Attributes(const tinyxml2::XMLElement& node, const std::set<string>& allowed)
{
    for (auto* attr = node.FirstAttribute(); attr; attr = attr->Next())
        if (!allowed.count(attr->Name())) throw std::runtime_error("unknown policy attribute");
}

Targets ReadPolicy(const fs::path& file, fs::path& baseline)
{
    tinyxml2::XMLDocument doc;
    if (doc.LoadFile(file.u8string().c_str()) != tinyxml2::XML_SUCCESS)
        throw std::runtime_error("cannot read verification policy");
    const auto* root = doc.FirstChildElement("verification");
    if (!root || doc.RootElement() != root || root->NextSiblingElement())
        throw std::runtime_error("invalid policy root");
    Attributes(*root, {"baseline"});
    baseline = file.parent_path() / fs::u8path(Required(*root, "baseline"));
    Targets targets;
    for (auto* node = root->FirstChildElement(); node; node = node->NextSiblingElement()) {
        if (string(node->Name()) != "target") throw std::runtime_error("unknown policy element");
        //v0.16.33 §4: pending marks an AI-drafted target (harvested
        //examples or unconfirmed contracts) that strict must refuse.
        Attributes(*node, {"name", "pending"});
        auto added = targets.emplace(Required(*node, "name"), Target{});
        if (!added.second) throw std::runtime_error("duplicate verification target");
        if (const char* pending = node->Attribute("pending")) {
            const string value = pending;
            if (value != "true" && value != "false")
                throw std::runtime_error("invalid pending attribute");
            added.first->second.pending = value == "true";
        }
        std::set<string> ids;
        for (auto* row = node->FirstChildElement(); row; row = row->NextSiblingElement()) {
            if (string(row->Name()) != "example" || row->FirstChildElement())
                throw std::runtime_error("invalid example");
            Attributes(*row, {"name", "inputs", "expected"});
            Example sample{Required(*row, "name")};
            if (!ids.insert(sample.name).second) throw std::runtime_error("duplicate example");
            if (!row->Attribute("inputs")) throw std::runtime_error("missing inputs");
            std::istringstream inputs(row->Attribute("inputs"));
            for (string input; inputs >> input;) sample.inputs.push_back(input);
            if (row->Attribute("expected")) sample.expected = row->Attribute("expected");
            added.first->second.examples.push_back(std::move(sample));
        }
    }
    if (targets.empty()) throw std::runtime_error("empty policy");
    return targets;
}