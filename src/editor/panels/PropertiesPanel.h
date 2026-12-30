#pragma once
#include <cstdint>
#include <functional>
#include <string>

class Scene;
class SceneNode;

// Inspector for the selected object's properties.
class PropertiesPanel {
public:
    PropertiesPanel(Scene* scene, std::function<void(SceneNode*)> openScript);
    void render();
    std::function<void()>           m_openUVEditor;   // "UV Editor" button
    std::function<void(SceneNode*)> m_editMesh;   // "Edit Mesh" button: go into Modeling mode
    std::function<void()>           m_editCollisionGroups;   // "Edit..." next to Collision Group
    std::function<void(uint64_t)>   m_openMaterials;   // the Material Editor (on this MaterialVariant; 0 = any)

private:
    void drawModifiers(SceneNode& node);   // a mesh part's modifier stack (MeshModifiers.h)
    void renderProperties(SceneNode* node);
    void renderGui(SceneNode* node);
    void renderAttributes(SceneNode* node);   // Attributes + Tags
    const char* className(const SceneNode* node) const;
    void copyToSelection(SceneNode* node, const std::string& before);   // several selected

    std::string m_newAttrName, m_newAttrError, m_newTag;
    std::string m_propertyFilter;   // Roblox-style property search, retained while selection changes
    int         m_newAttrType = 1;             // Number
    Scene*                          m_scene;
    std::function<void(SceneNode*)> m_openScript;
};
