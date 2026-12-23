// Roblox's older joints on import (RobloxFile.cpp): Weld, ManualWeld, Snap, Glue, Motor and
// Motor6D come in as legacy joints with their C0 / C1 (scaled to our size), Motor6Ds in a model
// with a Humanoid become character joints (animations move the limbs), HingeConstraint limits
// come across, and exporting writes them back as the same classes with C0 / C1.
//
//   RobloxJointImportTests
#include "renderer/Mesh.h"
#include "scene/LegacyJoints.h"
#include "scene/RobloxFile.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"

#include <glm/gtc/matrix_transform.hpp>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}
bool near(glm::vec3 a, glm::vec3 b, float tol = 0.02f) { return glm::length(a - b) < tol; }
std::string str(glm::vec3 v) {
    char b[96];
    std::snprintf(b, sizeof b, "(%.3f, %.3f, %.3f)", v.x, v.y, v.z);
    return b;
}

// A CFrame property: position (studs) and a turn of `deg` degrees about Z.
std::string cframe(const char* name, glm::vec3 p, float deg = 0.0f) {
    const float a = glm::radians(deg), c = std::cos(a), s = std::sin(a);
    std::ostringstream o;
    o << "<CoordinateFrame name=\"" << name << "\"><X>" << p.x << "</X><Y>" << p.y << "</Y><Z>" << p.z << "</Z>"
      << "<R00>" << c << "</R00><R01>" << -s << "</R01><R02>0</R02>"
      << "<R10>" << s << "</R10><R11>" << c << "</R11><R12>0</R12>"
      << "<R20>0</R20><R21>0</R21><R22>1</R22></CoordinateFrame>";
    return o.str();
}
std::string part(const std::string& ref, const std::string& name, glm::vec3 pos, bool anchored, const std::string& inside = "") {
    std::ostringstream o;
    o << "<Item class=\"Part\" referent=\"" << ref << "\"><Properties><string name=\"Name\">" << name << "</string>"
      << cframe("CFrame", pos) << "<Vector3 name=\"size\"><X>2</X><Y>2</Y><Z>2</Z></Vector3>"
      << "<bool name=\"Anchored\">" << (anchored ? "true" : "false") << "</bool></Properties>" << inside << "</Item>";
    return o.str();
}
std::string joint(const char* cls, const std::string& name, const std::string& p0, const std::string& p1,
                  glm::vec3 c0, glm::vec3 c1, float c0deg = 0.0f, const std::string& extra = "") {
    std::ostringstream o;
    o << "<Item class=\"" << cls << "\"><Properties><string name=\"Name\">" << name << "</string>"
      << "<Ref name=\"Part0\">" << p0 << "</Ref><Ref name=\"Part1\">" << p1 << "</Ref>"
      << cframe("C0", c0, c0deg) << cframe("C1", c1) << extra << "</Properties></Item>";
    return o.str();
}
SceneNode* find(SceneNode* root, const std::string& name) {
    if (root->name == name) return root;
    for (auto& c : root->children)
        if (SceneNode* f = find(c.get(), name)) return f;
    return nullptr;
}
} // namespace

int main() {
    Mesh::headless = true;   // (no graphics card needed)
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "gb-roblox-joints";
    fs::create_directories(dir);

    // A cart: an anchored base, a wheel held by a Weld 3 studs to the right, a door on a Motor6D
    // turned 90 degrees, a ManualWeld and a Glue; a limited hinge; and an NPC (a model with a
    // Humanoid) whose arm hangs on a Motor6D.
    std::ostringstream x;
    x << "<roblox version=\"4\">"
      << "<Item class=\"Model\" referent=\"M\"><Properties><string name=\"Name\">Cart</string></Properties>"
      << part("B", "Base", {0, 10, 0}, true)
      << part("W", "Wheel", {0, 0, 0}, false)
      << part("D", "Door", {0, 0, 0}, false)
      << part("G", "Glued", {0, 0, 0}, false)
      << joint("Weld", "WheelWeld", "B", "W", {3, 0, 0}, {0, 0, 0})
      << joint("Motor6D", "DoorMotor", "B", "D", {0, 2, 0}, {0, 0, 1}, 90.0f,
               "<float name=\"DesiredAngle\">0.5</float><float name=\"MaxVelocity\">0.1</float>")
      << joint("ManualWeld", "Manual", "B", "G", {0, -2, 0}, {0, 0, 0})
      << joint("Glue", "OldGlue", "B", "G", {0, -2, 0}, {0, 0, 0})
      << "<Item class=\"Attachment\" referent=\"A0\"><Properties><string name=\"Name\">A0</string></Properties></Item>"
      << "<Item class=\"HingeConstraint\"><Properties><string name=\"Name\">DoorHinge</string>"
      << "<bool name=\"LimitsEnabled\">true</bool><float name=\"LowerAngle\">-10</float><float name=\"UpperAngle\">80</float>"
      << "</Properties></Item>"
      << "</Item>"
      << "<Item class=\"Model\" referent=\"N\"><Properties><string name=\"Name\">Npc</string></Properties>"
      << "<Item class=\"Humanoid\"><Properties><string name=\"Name\">Humanoid</string></Properties></Item>"
      << part("T", "Torso", {10, 3, 0}, false, joint("Motor6D", "Right Shoulder", "T", "R", {1, 0.5, 0}, {-0.5, 0.5, 0}))
      << part("R", "Right Arm", {11.5, 3, 0}, false)
      << "</Item>"
      << "</roblox>";
    const fs::path in = dir / "cart.rbxmx";
    { std::ofstream f(in); f << x.str(); }

    Scene scene;
    RobloxFile::Report report;
    std::string err;
    auto top = RobloxFile::importModel(scene, nullptr, in.string(), report, err);
    check(err.empty() && top.size() == 2, "the cart and the NPC import: " + err);
    if (top.size() != 2) return 1;
    SceneNode* cart = top[0];
    SceneNode* npc = top[1];

    SceneNode* weld = find(cart, "WheelWeld");
    check(weld && weld->isConstraint() && weld->legacyJoint == 1, "a Weld stays a Weld (legacy joint 1)");
    if (weld) {
        check(near(glm::vec3(weld->jointC0[3]), {1.5f, 0, 0}), "its C0 is 3 studs = 1.5 of ours: " + str(glm::vec3(weld->jointC0[3])));
        SceneNode* base = find(cart, "Base");
        SceneNode* wheel = find(cart, "Wheel");
        check(base && wheel && weld->ref0 == base->id && weld->ref1 == wheel->id, "it joins the Base and the Wheel");
    }
    SceneNode* motor = find(cart, "DoorMotor");
    check(motor && motor->legacyJoint == 2, "a Motor6D comes across (it used to be dropped)");
    if (motor) {
        check(near(glm::vec3(motor->jointC0[3]), {0, 1, 0}) && near(glm::vec3(motor->jointC1[3]), {0, 0, 0.5f}), "its C0 and C1, at our size");
        check(near(glm::vec3(motor->jointC0[0]), {0, 1, 0}), "C0's turn comes across: " + str(glm::vec3(motor->jointC0[0])));
        check(std::fabs(motor->desiredAngle - 0.5f) < 1e-4f && std::fabs(motor->maxVelocity - 0.1f) < 1e-4f, "DesiredAngle and MaxVelocity");
        check(!motor->characterJoint, "no Humanoid in the cart: an ordinary joint");
    }
    SceneNode* manual = find(cart, "Manual");
    SceneNode* glue = find(cart, "OldGlue");
    check(manual && manual->legacyJoint == 1 && glue && glue->legacyJoint == 1, "ManualWeld and Glue come across as welds");
    SceneNode* hinge = find(cart, "DoorHinge");
    check(hinge && hinge->joint.angularLimitsEnabled && std::fabs(hinge->joint.lowerAngle + 10.0f) < 1e-4f &&
              std::fabs(hinge->joint.upperAngle - 80.0f) < 1e-4f, "a hinge's LimitsEnabled, LowerAngle and UpperAngle");

    SceneNode* shoulder = find(npc, "Right Shoulder");
    check(shoulder && shoulder->legacyJoint == 2 && shoulder->characterJoint, "a Motor6D in a model with a Humanoid is a character joint");
    if (shoulder) check(near(glm::vec3(shoulder->jointC0Rest[3]), {0.5f, 0.25f, 0}), "its resting C0 is kept for animations");

    // The weld puts the wheel where C0 * C1:Inverse() says (the base is anchored, so the wheel moves).
    LegacyJoints::update(scene, 1.0f / 60.0f);
    if (SceneNode* wheel = find(cart, "Wheel"); wheel && weld) {
        SceneNode* base = find(cart, "Base");
        const glm::vec3 want = glm::vec3((LegacyJoints::frameOf(base) * LegacyJoints::offset(weld))[3]);
        const glm::vec3 got = glm::vec3(LegacyJoints::frameOf(wheel)[3]);
        check(near(got, want), "the wheel sits where the Weld says: " + str(got) + " (want " + str(want) + ")");
    }

    // Export writes them back as the same classes, with C0 / C1 at Roblox's size.
    const fs::path out = dir / "cart-out.rbxmx";
    check(RobloxFile::exportModel(scene, {cart}, out.string(), err), "export: " + err);
    std::ifstream f(out);
    std::stringstream ss;
    ss << f.rdbuf();
    const std::string xml = ss.str();
    check(xml.find("class=\"Motor6D\"") != std::string::npos, "export writes a Motor6D");
    check(xml.find("class=\"Weld\"") != std::string::npos, "and a Weld");
    check(xml.find("name=\"C0\"><X>3</X>") != std::string::npos, "with its C0 back in studs");
    check(xml.find("name=\"LimitsEnabled\">true") != std::string::npos, "and the hinge's limits");

    // And they import again the same.
    RobloxFile::Report again;
    Scene scene2;
    auto top2 = RobloxFile::importModel(scene2, nullptr, out.string(), again, err);
    SceneNode* weld2 = top2.empty() ? nullptr : find(top2[0], "WheelWeld");
    check(weld2 && weld2->legacyJoint == 1 && near(glm::vec3(weld2->jointC0[3]), {1.5f, 0, 0}), "a round trip keeps the Weld's C0");

    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "FAILED " : "all good ") << failures << "\n";
    return failures ? 1 : 0;
}
