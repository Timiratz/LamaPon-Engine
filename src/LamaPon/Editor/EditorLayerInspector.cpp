#include "LamaPon/Editor/EditorLayer.h"

#include "LamaPon/Editor/EditorLayerShared.h"
#include "LamaPon/Editor/DataAssetSchema.h"
#include "LamaPon/Editor/EditorGuiRenderer.h"

#include "LamaPon/Animation/AnimatorController.h"
#include "LamaPon/Assets/AssetManager.h"
#include "LamaPon/Audio/AudioSystem.h"
#include "LamaPon/Components/AudioListenerComponent.h"
#include "LamaPon/Components/AudioSourceComponent.h"
#include "LamaPon/Components/BoxCollider2DComponent.h"
#include "LamaPon/Components/BoxCollider3DComponent.h"
#include "LamaPon/Components/CameraComponent.h"
#include "LamaPon/Components/CapsuleCollider3DComponent.h"
#include "LamaPon/Components/CharacterControllerComponent.h"
#include "LamaPon/Components/CircleCollider2DComponent.h"
#include "LamaPon/Components/PolygonCollider2DComponent.h"
#include "LamaPon/Components/Light2DComponent.h"
#include "LamaPon/Components/ConvexHullCollider3DComponent.h"
#include "LamaPon/Components/DirectionalLightComponent.h"
#include "LamaPon/Components/InputMoverComponent.h"
#include "LamaPon/Components/JointComponent.h"
#include "LamaPon/Components/LODGroupComponent.h"
#include "LamaPon/Components/MeshCollider3DComponent.h"
#include "LamaPon/Components/MeshRendererComponent.h"
#include "LamaPon/Components/ModelRendererComponent.h"
#include "LamaPon/Components/NativeScriptComponent.h"
#include "LamaPon/Components/NavMeshAgentComponent.h"
#include "LamaPon/Components/NavMeshComponent.h"
#include "LamaPon/Components/ParticleSystemComponent.h"
#include "LamaPon/Components/SpriteParticles2DComponent.h"
#include "LamaPon/Components/PointLightComponent.h"
#include "LamaPon/Components/ReflectionProbeComponent.h"
#include "LamaPon/Components/RenderCullingComponent.h"
#include "LamaPon/Components/RigidbodyComponent.h"
#include "LamaPon/Components/BillboardComponent.h"
#include "LamaPon/Components/RotatorComponent.h"
#include "LamaPon/Components/NetworkIdentityComponent.h"
#include "LamaPon/Components/SphereCollider3DComponent.h"
#include "LamaPon/Components/SpotLightComponent.h"
#include "LamaPon/Components/SpriteAnimatorComponent.h"
#include "LamaPon/Components/SpriteRendererComponent.h"
#include "LamaPon/Components/SpriteMaskComponent.h"
#include "LamaPon/Components/Sway2DComponent.h"
#include "LamaPon/Components/Blink2DComponent.h"
#include "LamaPon/Components/SpriteSkin2DComponent.h"
#include "LamaPon/Components/Rig2DComponent.h"
#include "LamaPon/Components/Keyform2DComponent.h"
#include "LamaPon/Components/ParallaxLayerComponent.h"
#include "LamaPon/Components/TextRendererComponent.h"
#include "LamaPon/Components/TilemapComponent.h"
#include "LamaPon/Components/TransformAnimatorComponent.h"
#include "LamaPon/Components/UIButtonComponent.h"
#include "LamaPon/Components/UICanvasComponent.h"
#include "LamaPon/Components/UIImageComponent.h"
#include "LamaPon/Components/UIInputFieldComponent.h"
#include "LamaPon/Components/UILayoutGroupComponent.h"
#include "LamaPon/Components/UIRectTransformComponent.h"
#include "LamaPon/Components/UIScrollViewComponent.h"
#include "LamaPon/Components/UISliderComponent.h"
#include "LamaPon/Components/UIToggleComponent.h"
#include "LamaPon/Core/PathUtils.h"
#include "LamaPon/Graphics/GraphicsDevice.h"
#include "LamaPon/Graphics/LitMaterialAsset.h"
#include "LamaPon/Graphics/ShaderDiagnostics.h"
#include "LamaPon/Graphics/ShaderManifest.h"
#include "LamaPon/Input/InputSystem.h"
#include "LamaPon/Scene/Scene.h"
#include "LamaPon/Physics/CollisionTypes.h"
#include "LamaPon/Physics/PhysicsSettings.h"
#include "LamaPon/Scripting/GameModuleHost.h"

#include <imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>

using namespace LamaPon::EditorDetail;

namespace
{
    // Inspectorの既定幅
    constexpr float InspectorWidth = 360.0f;

    // Materialへ割り当て可能か調べます(assets: アセット管理, path: シェーダーパス, error: 任意のエラー出力)。
    [[nodiscard]] bool IsAssignableMaterialShaderAsset(
        LamaPon::AssetManager& assets,
        const std::filesystem::path& path,
        std::string* error = nullptr)
    {
        if (error != nullptr)
        {
            error->clear();
        }
        if (IsAssignableShaderAsset(path))
        {
            return true;
        }
        if (!IsShaderManifestAsset(path))
        {
            return false;
        }

        // シェーダー定義
        LamaPon::ShaderAssetDesc manifest;
        // シェーダー読込エラー
        std::string manifestError;
        if (!LamaPon::LoadShaderAssetDesc(
                assets,
                path,
                manifest,
                manifestError))
        {
            if (error != nullptr)
            {
                *error = std::move(manifestError);
            }
            return false;
        }
        if (manifest.type != LamaPon::ShaderAssetType::Material)
        {
            if (error != nullptr)
            {
                *error = "Materialへ割り当てるShader Manifestのtypeは"
                    "'material'である必要があります。";
            }
            return false;
        }
        return true;
    }

    // 番号とレイヤー名を組み合わせます(names: レイヤー名一覧, layerIndex: 表示する番号)。
    [[nodiscard]] std::string CollisionLayerLabel(
        const std::array<
            std::string,
            LamaPon::CollisionLayerCount>& names,
        const std::uint32_t layerIndex)
    {
        // レイヤーの表示名
        std::string label = std::to_string(layerIndex);
        if (!names[layerIndex & 31u].empty())
        {
            label += ": ";
            label += names[layerIndex & 31u];
        }
        return label;
    }

    // 衝突レイヤーを選択します(label: 入力欄ID, names: レイヤー名一覧, layer: 選択番号入出力)。
    [[nodiscard]] bool DrawCollisionLayerCombo(
        const char* label,
        const std::array<
            std::string,
            LamaPon::CollisionLayerCount>& names,
        std::uint32_t& layer)
    {
        // レイヤー変更の有無
        bool changed = false;
        // 選択中のレイヤー名
        const std::string preview =
            CollisionLayerLabel(names, layer & 31u);
        if (ImGui::BeginCombo(label, preview.c_str()))
        {
            // 選択候補のレイヤー番号
            for (std::uint32_t index = 0;
                index < LamaPon::CollisionLayerCount;
                ++index)
            {
                // 現在の選択候補か
                const bool selected = index == layer;
                if (ImGui::Selectable(
                        CollisionLayerLabel(
                            names,
                            index).c_str(),
                        selected))
                {
                    layer = index;
                    changed = true;
                }
                if (selected)
                {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        return changed;
    }

    // 衝突対象のビットを編集します(label: 入力欄ID, names: レイヤー名一覧, mask: 衝突マスク入出力)。
    [[nodiscard]] bool DrawCollisionMaskCombo(
        const char* label,
        const std::array<
            std::string,
            LamaPon::CollisionLayerCount>& names,
        std::uint32_t& mask)
    {
        // マスク変更の有無
        bool changed = false;
        // 衝突対象数の表示
        std::string preview;
        if (mask == 0xFFFFFFFFu)
        {
            preview = "すべて";
        }
        else if (mask == 0u)
        {
            preview = "なし";
        }
        else
        {
            // 衝突対象のレイヤー数
            int enabled = 0;
            // 衝突レイヤー番号
            for (std::uint32_t index = 0;
                index < LamaPon::CollisionLayerCount;
                ++index)
            {
                enabled +=
                    (mask >> index) & 1u;
            }
            preview = std::to_string(enabled) + "個";
        }
        // 「すべて／なし」は無名レイヤーも含む全ビットを変更します。
        if (ImGui::BeginCombo(label, preview.c_str()))
        {
            if (ImGui::Selectable(
                "すべて",
                false,
                ImGuiSelectableFlags_NoAutoClosePopups))
            {
                mask = 0xFFFFFFFFu;
                changed = true;
            }
            if (ImGui::Selectable(
                "なし",
                false,
                ImGuiSelectableFlags_NoAutoClosePopups))
            {
                mask = 0u;
                changed = true;
            }
            ImGui::Separator();
            // 衝突レイヤー番号
            for (std::uint32_t index = 0;
                index < LamaPon::CollisionLayerCount;
                ++index)
            {
                if (index != 0
                    && names[index].empty())
                {
                    continue;
                }
                // 衝突対象の有効状態
                bool on = ((mask >> index) & 1u) != 0;
                if (ImGui::Checkbox(
                    CollisionLayerLabel(
                        names,
                        index).c_str(),
                    &on))
                {
                    if (on)
                    {
                        mask |= (1u << index);
                    }
                    else
                    {
                        mask &= ~(1u << index);
                    }
                    changed = true;
                }
            }
            ImGui::EndCombo();
        }
        return changed;
    }

    // 形状の表示名を返します(shape: プリミティブ形状)。
    const char* ShapeName(const LamaPon::PrimitiveShape shape) noexcept
    {
        switch (shape)
        {
        case LamaPon::PrimitiveShape::Cube:
            return "立方体";
        case LamaPon::PrimitiveShape::Sphere:
            return "球";
        case LamaPon::PrimitiveShape::Cylinder:
            return "円柱";
        case LamaPon::PrimitiveShape::Plane:
            return "平面";
        default:
            return "不明";
        }
    }

    // 値の表示を120バイトで省略します(value: 表示する値)。
    std::string TruncatePrefabValue(
        std::string value)
    {
        // 省略前の最大バイト数
        constexpr std::size_t MaximumLength = 120;
        if (value.size() > MaximumLength)
        {
            value.resize(MaximumLength);
            value += "...";
        }
        return value;
    }

    struct NativePropertyEditResult final
    {
        // スキーマの有効性
        bool hasSchema{};
        // 値の変更有無
        bool changed{};
        // 編集の確定有無
        bool committed{};
        // スキーマ編集のエラー
        std::string error;
    };

    // JSONのキーまたは配列添字を介して値を読み書きします。
    struct SchemaValueSlot final
    {
        // 借用するJSON格納先
        nlohmann::json* container{};
        // オブジェクトのキー
        std::string key;
        // 配列要素の添字
        std::size_t index{};
        // 配列要素を参照するか
        bool isArrayElement{};

        // 参照先のキーまたは添字が存在するか調べます。
        [[nodiscard]] bool Has() const
        {
            if (container == nullptr)
            {
                return false;
            }
            return isArrayElement
                ? container->is_array()
                    && index < container->size()
                : container->is_object()
                    && container->contains(key);
        }

        // 値を借用します; Has()で存在を確認してから呼び出します。
        [[nodiscard]] const nlohmann::json& Get() const
        {
            return isArrayElement
                ? container->at(index)
                : container->at(key);
        }

        // 未設定の値を補い参照を返します(fallback: 未設定時の値)。
        [[nodiscard]] nlohmann::json& GetOrCreate(
            nlohmann::json fallback) const
        {
            if (!Has())
            {
                Set(std::move(fallback));
            }
            return isArrayElement
                ? container->at(index)
                : container->at(key);
        }

        // 参照先へ値を設定します(value: 保存する値)。
        void Set(nlohmann::json value) const
        {
            if (container == nullptr)
            {
                return;
            }
            if (isArrayElement)
            {
                if (!container->is_array())
                {
                    *container = nlohmann::json::array();
                }
                while (container->size() <= index)
                {
                    container->push_back(nlohmann::json{});
                }
                container->at(index) = std::move(value);
                return;
            }
            (*container)[key] = std::move(value);
        }
    };

    // アセット参照を編集します(controlId: 入力欄ID, field: 項目定義, value: 参照パス入出力)。
    using AssetFieldDrawer = std::function<bool(
        const char* controlId,
        const nlohmann::json& field,
        std::string& value)>;

    struct SchemaFieldEdit final
    {
        // 値の変更有無
        bool changed{};
        // 編集の確定有無
        bool committed{};
    };

    // 定義順にプロパティを編集します(properties: 値入出力, fields: 項目定義一覧, idPrefix: 入力欄ID接頭辞, drawAssetField: アセット編集処理)。
    SchemaFieldEdit DrawSchemaFields(
        nlohmann::json& properties,
        const nlohmann::json& fields,
        const std::string& idPrefix,
        const AssetFieldDrawer& drawAssetField);

    // 型に応じて項目を編集します(slot: 値の参照先, field: 項目定義, controlId: 入力欄ID, type: 型名, drawAssetField: アセット編集処理)。
    SchemaFieldEdit DrawSchemaValue(
        const SchemaValueSlot& slot,
        const nlohmann::json& field,
        const std::string& controlId,
        const std::string& type,
        const AssetFieldDrawer& drawAssetField)
    {
        // 項目の編集結果
        SchemaFieldEdit result;
        // 入力値の変更有無
        bool itemChanged{};
        // 即時確定する変更か
        bool immediateCommit{};

        if (type == "bool")
        {
            // 入力する項目の値
            bool value = field.value("default", false);
            if (slot.Has() && slot.Get().is_boolean())
            {
                value = slot.Get().get<bool>();
            }
            itemChanged = ImGui::Checkbox(
                controlId.c_str(),
                &value);
            if (itemChanged)
            {
                slot.Set(value);
                immediateCommit = true;
            }
        }
        else if (type == "int")
        {
            // 入力する項目の値
            int value = field.value("default", 0);
            if (slot.Has()
                && slot.Get().is_number_integer())
            {
                value = slot.Get().get<int>();
            }
            if (field.contains("min")
                && field.contains("max"))
            {
                // 入力値の下限
                const int minimum = field.at("min").get<int>();
                // 入力値の上限
                const int maximum = field.at("max").get<int>();
                itemChanged = ImGui::SliderInt(
                    controlId.c_str(),
                    &value,
                    minimum,
                    maximum);
            }
            else
            {
                // ドラッグの変更量
                const float step = field.value("step", 1.0f);
                itemChanged = ImGui::DragInt(
                    controlId.c_str(),
                    &value,
                    step);
            }
            if (itemChanged)
            {
                slot.Set(value);
            }
        }
        else if (type == "float")
        {
            // 入力する項目の値
            float value = field.value("default", 0.0f);
            if (slot.Has() && slot.Get().is_number())
            {
                value = slot.Get().get<float>();
            }
            if (field.contains("min")
                && field.contains("max"))
            {
                // 入力値の下限
                const float minimum =
                    field.at("min").get<float>();
                // 入力値の上限
                const float maximum =
                    field.at("max").get<float>();
                itemChanged = ImGui::SliderFloat(
                    controlId.c_str(),
                    &value,
                    minimum,
                    maximum);
            }
            else
            {
                // ドラッグの変更量
                const float step = field.value("step", 0.1f);
                itemChanged = ImGui::DragFloat(
                    controlId.c_str(),
                    &value,
                    step);
            }
            if (itemChanged)
            {
                slot.Set(value);
            }
        }
        else if (type == "string")
        {
            // スキーマの既定値
            const auto initial = LamaPon::EditorDetail::SchemaDefaultValue(field);
            // 入力する項目の値
            std::string value = initial.is_string()
                ? initial.get<std::string>() : std::string{};
            if (slot.Has() && slot.Get().is_string())
            {
                value = slot.Get().get<std::string>();
            }
            // 文字列の選択候補
            const auto options = LamaPon::EditorDetail::SchemaStringOptions(field);
            if (!options.empty())
            {
                // 選択中の候補表示
                std::string preview = value;
                // 文字列の候補
                for (const auto& option : options)
                {
                    if (option.value == value)
                    {
                        preview = option.displayName;
                        break;
                    }
                }
                // 未知の既存値は表示・保存を保ち、選び直すまで変更しません。
                if (ImGui::BeginCombo(controlId.c_str(), preview.c_str()))
                {
                    // 要素または候補の添字
                    for (std::size_t index = 0; index < options.size(); ++index)
                    {
                        // 文字列の候補
                        const auto& option = options[index];
                        // 現在の選択候補か
                        const bool selected = option.value == value;
                        ImGui::PushID(static_cast<int>(index));
                        if (ImGui::Selectable(option.displayName.c_str(), selected))
                        {
                            slot.Set(option.value);
                            itemChanged = true;
                            immediateCommit = true;
                        }
                        if (selected)
                        {
                            ImGui::SetItemDefaultFocus();
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndCombo();
                }
            }
            else
            {
                // 文字列の入力バッファ
                std::array<char, 512> buffer{};
                strncpy_s(
                    buffer.data(),
                    buffer.size(),
                    value.c_str(),
                    _TRUNCATE);
                itemChanged = ImGui::InputText(
                    controlId.c_str(),
                    buffer.data(),
                    buffer.size());
                if (itemChanged)
                {
                    slot.Set(std::string{ buffer.data() });
                }
            }
        }
        else if (type == "asset")
        {
            // 入力する項目の値
            std::string value = field.value(
                "default",
                std::string{});
            if (slot.Has() && slot.Get().is_string())
            {
                value = slot.Get().get<std::string>();
            }
            if (drawAssetField)
            {
                itemChanged = drawAssetField(
                    controlId.c_str(),
                    field,
                    value);
                if (itemChanged)
                {
                    slot.Set(value);
                    immediateCommit = true;
                }
            }
            else
            {
                ImGui::TextDisabled(
                    "%s",
                    value.empty()
                        ? "なし"
                        : value.c_str());
            }
        }
        else if (type == "vec2"
            || type == "vec3"
            || type == "vec4"
            || type == "color3"
            || type == "color4")
        {
            // ベクトルの成分数
            const std::size_t count =
                SchemaComponentCount(type);
            // 入力する項目の値
            std::array<float, 4> value{
                0.0f,
                0.0f,
                0.0f,
                type.starts_with("color") ? 1.0f : 0.0f
            };
            // 数値要素を表示成分へ読み込みます(array: 値の配列)。
            const auto readArray =
                [&value, count](const nlohmann::json& array)
                {
                    if (!array.is_array())
                    {
                        return;
                    }
                    // 要素または候補の添字
                    for (std::size_t index = 0;
                        index < count && index < array.size();
                        ++index)
                    {
                        if (array.at(index).is_number())
                        {
                            value[index] =
                                array.at(index).get<float>();
                        }
                    }
                };
            if (field.contains("default"))
            {
                readArray(field.at("default"));
            }
            if (slot.Has())
            {
                readArray(slot.Get());
            }

            if (type == "color3")
            {
                itemChanged = ImGui::ColorEdit3(
                    controlId.c_str(),
                    value.data());
            }
            else if (type == "color4")
            {
                itemChanged = ImGui::ColorEdit4(
                    controlId.c_str(),
                    value.data());
            }
            else if (count == 2)
            {
                itemChanged = ImGui::DragFloat2(
                    controlId.c_str(),
                    value.data(), 0.01f);
            }
            else if (count == 3)
            {
                itemChanged = ImGui::DragFloat3(
                    controlId.c_str(),
                    value.data(), 0.01f);
            }
            else
            {
                itemChanged = ImGui::DragFloat4(
                    controlId.c_str(),
                    value.data(), 0.01f);
            }
            if (itemChanged)
            {
                // 保存する成分配列
                auto array = nlohmann::json::array();
                // 要素または候補の添字
                for (std::size_t index = 0;
                    // ベクトルの成分数
                    index < count;
                    ++index)
                {
                    array.push_back(value[index]);
                }
                slot.Set(std::move(array));
            }
        }
        else if (type == "object")
        {
            // 借用する子オブジェクト
            auto& child = slot.GetOrCreate(
                SchemaDefaultValue(field));
            if (!child.is_object())
            {
                child = nlohmann::json::object();
            }
            if (field.contains("fields")
                && field.at("fields").is_array())
            {
                ImGui::Indent();
                // 子項目の編集結果
                const auto edit = DrawSchemaFields(
                    child,
                    field.at("fields"),
                    controlId,
                    drawAssetField);
                ImGui::Unindent();
                itemChanged = edit.changed;
                immediateCommit = edit.committed;
            }
        }
        else
        {
            ImGui::TextDisabled(
                "未対応の型「%s」",
                type.c_str());
        }

        result.changed = itemChanged;
        result.committed = immediateCommit
            || ImGui::IsItemDeactivatedAfterEdit();
        return result;
    }

    // 可変長リストを編集します(properties: 値入出力, name: プロパティ名, field: 項目定義, controlId: 入力欄ID, drawAssetField: アセット編集処理)。
    SchemaFieldEdit DrawSchemaList(
        nlohmann::json& properties,
        const std::string& name,
        const nlohmann::json& field,
        const std::string& controlId,
        const AssetFieldDrawer& drawAssetField)
    {
        // リストの編集結果
        SchemaFieldEdit result;
        // 未指定時の要素定義
        static const nlohmann::json defaultItem =
            nlohmann::json{ { "type", "float" } };
        // 借用する要素定義
        const auto& item = field.contains("item")
                && field.at("item").is_object()
            ? field.at("item")
            : defaultItem;
        // 要素の型名
        const std::string itemType = item.contains("type")
                && item.at("type").is_string()
            ? Lowercase(item.at("type").get<std::string>())
            : std::string{ "float" };

        if (!properties.contains(name)
            || !properties.at(name).is_array())
        {
            properties[name] = nlohmann::json::array();
        }
        // 借用する編集対象配列
        auto& values = properties.at(name);

        if (ImGui::SmallButton(
                (std::string{ "＋ 追加##" } + controlId)
                    .c_str()))
        {
            values.push_back(SchemaDefaultValue(item));
            result.changed = true;
            result.committed = true;
        }
        ImGui::SameLine();
        ImGui::TextDisabled(
            "%zu件",
            values.size());

        // 削除対象なしの添字
        constexpr std::size_t NoRemoval =
            static_cast<std::size_t>(-1);
        // 描画後に削除する添字
        std::size_t removeIndex = NoRemoval;
        // 編集する要素の添字
        for (std::size_t index = 0;
            index < values.size();
            ++index)
        {
            // 要素入力欄のID
            const std::string elementId = controlId
                + "_"
                + std::to_string(index);
            ImGui::PushID(static_cast<int>(index));
            if (ImGui::SmallButton("－"))
            {
                removeIndex = index;
            }
            ImGui::SameLine();
            ImGui::Text("%zu", index);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(-1.0f);

            // 配列要素への参照
            const SchemaValueSlot slot{
                &values,
                {},
                index,
                true
            };
            // 要素の編集結果
            SchemaFieldEdit edit;
            if (itemType == "object")
            {
                ImGui::NewLine();
                // 借用する要素オブジェクト
                auto& element = slot.GetOrCreate(
                    SchemaDefaultValue(item));
                if (!element.is_object())
                {
                    element = nlohmann::json::object();
                }
                if (item.contains("fields")
                    && item.at("fields").is_array())
                {
                    ImGui::Indent();
                    edit = DrawSchemaFields(
                        element,
                        item.at("fields"),
                        elementId,
                        drawAssetField);
                    ImGui::Unindent();
                }
            }
            else
            {
                edit = DrawSchemaValue(
                    slot,
                    item,
                    "##" + elementId,
                    itemType,
                    drawAssetField);
            }
            ImGui::PopID();
            result.changed = result.changed || edit.changed;
            result.committed =
                result.committed || edit.committed;
        }

        // 配列の参照と添字を保つため、要素の削除は全項目の描画後に行います。
        if (removeIndex != NoRemoval
            && removeIndex < values.size())
        {
            values.erase(
                values.begin()
                + static_cast<std::ptrdiff_t>(removeIndex));
            result.changed = true;
            result.committed = true;
        }
        return result;
    }

    // 定義順にプロパティを編集します(properties: 値入出力, fields: 項目定義一覧, idPrefix: 入力欄ID接頭辞, drawAssetField: アセット編集処理)。
    SchemaFieldEdit DrawSchemaFields(
        nlohmann::json& properties,
        const nlohmann::json& fields,
        const std::string& idPrefix,
        const AssetFieldDrawer& drawAssetField)
    {
        // 全項目の編集結果
        SchemaFieldEdit result;
        // 項目定義の添字
        std::size_t fieldIndex{};
        // 項目の定義
        for (const auto& field : fields)
        {
            if (!field.is_object()
                || !field.contains("name")
                || !field.at("name").is_string()
                || !field.contains("type")
                || !field.at("type").is_string())
            {
                ++fieldIndex;
                continue;
            }

            // 保存するプロパティ名
            const std::string name =
                field.at("name").get<std::string>();
            if (name.empty())
            {
                ++fieldIndex;
                continue;
            }
            // 小文字化した型名
            const std::string type = Lowercase(
                field.at("type").get<std::string>());
            // 項目の表示名
            const std::string displayName = field.value(
                "displayName",
                name);
            // 項目入力欄のID
            const std::string controlId = idPrefix
                + "_"
                + std::to_string(fieldIndex)
                + "_"
                + name;

            ImGui::TextUnformatted(displayName.c_str());
            ImGui::SetNextItemWidth(-1.0f);

            // 項目の編集結果
            SchemaFieldEdit edit;
            if (type == "list")
            {
                edit = DrawSchemaList(
                    properties,
                    name,
                    field,
                    controlId,
                    drawAssetField);
            }
            else
            {
                // プロパティへの参照
                const SchemaValueSlot slot{
                    &properties,
                    name,
                    0,
                    false
                };
                edit = DrawSchemaValue(
                    slot,
                    field,
                    "##" + controlId,
                    type,
                    drawAssetField);
            }

            if (field.contains("tooltip")
                && field.at("tooltip").is_string()
                && ImGui::IsItemHovered())
            {
                ImGui::SetTooltip(
                    "%s",
                    field.at("tooltip")
                        .get_ref<const std::string&>()
                        .c_str());
            }
            result.changed = result.changed || edit.changed;
            result.committed =
                result.committed || edit.committed;
            ++fieldIndex;
        }
        return result;
    }

    // スキーマで公開プロパティを編集します(properties: 値入出力, schemaJson: 定義JSON, drawAssetField: 任意のアセット編集処理)。
    NativePropertyEditResult DrawNativeScriptProperties(
        nlohmann::json& properties,
        const std::string_view schemaJson,
        const AssetFieldDrawer& drawAssetField = {})
    {
        // 公開プロパティ編集結果
        NativePropertyEditResult result;
        if (schemaJson.empty())
        {
            return result;
        }

        try
        {
            // 公開プロパティの定義
            const auto schema = nlohmann::json::parse(schemaJson);
            if (!schema.is_object()
                || !schema.contains("fields")
                || !schema.at("fields").is_array())
            {
                result.error =
                    "Inspectorスキーマのfields配列が見つかりません";
                return result;
            }

            result.hasSchema = true;
            // 公開項目の編集結果
            const auto edit = DrawSchemaFields(
                properties,
                schema.at("fields"),
                "NativeProperty",
                drawAssetField);
            result.changed = edit.changed;
            result.committed = edit.committed;
        }
        // スキーマ読込・編集時の失敗理由
        catch (const std::exception& exception)
        {
            result.hasSchema = false;
            result.error = exception.what();
        }
        return result;
    }

    // コンポーネントの表示名を返します(typeName: 終端済みの型名文字列)。
    const char* ComponentDisplayName(const std::string_view typeName) noexcept
    {
        if (typeName == "Camera")
        {
            return "Camera";
        }
        if (typeName == "DirectionalLight")
        {
            return "Directional Light";
        }
        if (typeName == "PointLight")
        {
            return "Point Light";
        }
        if (typeName == "SpotLight")
        {
            return "Spot Light";
        }
        if (typeName == "Light2D")
        {
            return "Light 2D";
        }
        if (typeName == "RenderCulling")
        {
            return "描画カリング";
        }
        if (typeName == "ReflectionProbe")
        {
            return "リフレクションプローブ";
        }
        if (typeName == "BoxCollider2D")
        {
            return "Box Collider 2D";
        }
        if (typeName == "CircleCollider2D")
        {
            return "Circle Collider 2D";
        }
        if (typeName == "PolygonCollider2D")
        {
            return "Polygon Collider 2D";
        }
        if (typeName == "BoxCollider3D")
        {
            return "Box Collider 3D";
        }
        if (typeName == "CapsuleCollider3D")
        {
            return "Capsule Collider 3D";
        }
        if (typeName == "SphereCollider3D")
        {
            return "Sphere Collider 3D";
        }
        if (typeName == "CharacterController")
        {
            return "Character Controller";
        }
        if (typeName == "MeshRenderer")
        {
            return "Mesh Renderer";
        }
        if (typeName == "ModelRenderer")
        {
            return "Model Renderer";
        }
        if (typeName == "SpriteRenderer")
        {
            return "Sprite Renderer";
        }
        if (typeName == "SpriteMask")
        {
            return "Sprite Mask";
        }
        if (typeName == "SpriteAnimator")
        {
            return "Sprite Animator";
        }
        if (typeName == "NavMesh")
        {
            return "NavMesh Surface";
        }
        if (typeName == "NavMeshAgent")
        {
            return "NavMesh Agent";
        }
        if (typeName == "ParticleSystem")
        {
            return "Particle System";
        }
        if (typeName == "SpriteParticles2D")
        {
            return "2D Sprite Particles";
        }
        if (typeName == "ConvexHullCollider3D")
        {
            return "Convex Hull Collider";
        }
        if (typeName == "MeshCollider3D")
        {
            return "Mesh Collider";
        }
        if (typeName == "UICanvas")
        {
            return "UI Canvas";
        }
        if (typeName == "UIRectTransform")
        {
            return "UI Rect Transform";
        }
        if (typeName == "UIButton")
        {
            return "UI Button";
        }
        if (typeName == "UIImage")
        {
            return "UI Image";
        }
        if (typeName == "UIToggle")
        {
            return "UI Toggle";
        }
        if (typeName == "UISlider")
        {
            return "UI Slider";
        }
        if (typeName == "UIInputField")
        {
            return "UI Input Field";
        }
        if (typeName == "UILayoutGroup")
        {
            return "UI Layout Group";
        }
        if (typeName == "UIScrollView")
        {
            return "UI Scroll View";
        }
        if (typeName == "Tilemap")
        {
            return "Tilemap";
        }
        if (typeName == "ParallaxLayer")
        {
            return "Parallax Layer";
        }
        if (typeName == "TextRenderer")
        {
            return "Text Renderer";
        }
        if (typeName == "AudioSource")
        {
            return "Audio Source";
        }
        if (typeName == "AudioListener")
        {
            return "Audio Listener";
        }
        if (typeName == "Rotator")
        {
            return "Rotator";
        }
        if (typeName == "Sway2D")
        {
            return "Sway 2D";
        }
        if (typeName == "Blink2D")
        {
            return "Blink 2D";
        }
        if (typeName == "SpriteSkin2D")
        {
            return "Sprite Skin 2D";
        }
        if (typeName == "Rig2D")
        {
            return "Rig 2D";
        }
        if (typeName == "Keyform2D")
        {
            return "Keyform 2D";
        }
        if (typeName == "TransformAnimator")
        {
            return "Transform Animator";
        }
        if (typeName == "Rigidbody")
        {
            return "Rigidbody";
        }
        if (typeName == "Joint")
        {
            return "Joint";
        }
        if (typeName == "LODGroup")
        {
            return "LOD Group";
        }
        if (typeName == "InputMover")
        {
            return "Input Mover";
        }
        return typeName.data();
    }
}

namespace LamaPon
{
    // 設定桁数を最大6桁に制限した小数表示書式を返します。
    std::string EditorLayer::InspectorFloatFormat() const
    {
        // 小数表示の桁数
        const auto decimals = std::min(
            m_projectSettings.inspectorDecimals,
            6u);
        return "%." + std::to_string(decimals) + "f";
    }

    // 選択Materialを編集用に読み込み、読込失敗を保持します。
    void EditorLayer::LoadMaterialInspectorDraft()
    {
        m_materialInspectorAsset = m_selectedAsset;
        m_materialInspectorLoaded = false;
        m_materialInspectorDirty = false;
        m_materialInspectorError.clear();

        if (!IsMaterialAsset(m_materialInspectorAsset))
        {
            return;
        }

        try
        {
            m_materialInspectorDraft = LoadLitMaterialAsset(
                m_graphics.Assets().ResolvePath(
                    m_materialInspectorAsset),
                &m_graphics.Assets().Database(),
                &m_graphics.Assets());
            m_materialInspectorLoaded = true;
        }
        // 読込・編集処理の例外
        catch (const std::exception& exception)
        {
            m_materialInspectorError = exception.what();
        }
    }

    // Shaderエラーとコードを開くボタンを描画します(shaderPath: 元のパス, error: 診断内容, identifier: UI識別子)。
    void EditorLayer::DrawShaderError(
        const std::filesystem::path& shaderPath,
        const std::string_view error,
        const char* const identifier)
    {
        if (error.empty())
        {
            return;
        }
        ImGui::PushID(identifier);
        ImGui::TextColored(
            ImVec4{ 1.0f, 0.35f, 0.30f, 1.0f },
            "Shader Error: %s",
            std::string{ error }.c_str());

        // 開くシェーダーのパス
        std::filesystem::path asset = shaderPath;
        // エラー行番号
        std::uint32_t line{};
        // エラー列番号
        std::uint32_t column{};
        // 解析したエラー位置
        if (const auto location =
                ParseShaderDiagnosticLocation(error))
        {
            // ルートパスの検証エラー
            std::error_code pathError;
            // 正規化したアセットルート
            const auto root = std::filesystem::weakly_canonical(
                m_graphics.Assets().AssetRoot(),
                pathError);
            // エラー内の参照パス
            auto candidate = location->path;
            if (!pathError && !candidate.is_absolute())
            {
                // シェーダー隣の候補パス
                const auto besideShader =
                    m_graphics.Assets().ResolvePath(
                        shaderPath.parent_path() / candidate);
                // 候補ファイルの検証エラー
                std::error_code regularFileError;
                candidate = std::filesystem::is_regular_file(
                        besideShader,
                        regularFileError)
                    && !regularFileError
                    ? besideShader
                    : m_graphics.Assets().ResolvePath(candidate);
            }
            // 参照パスの正規化エラー
            std::error_code canonicalError;
            // 正規化した参照パス
            const auto resolved = std::filesystem::weakly_canonical(
                candidate,
                canonicalError);
            if (!canonicalError
                && !pathError
                && IsPathWithin(root, resolved)
                && std::filesystem::is_regular_file(
                    resolved,
                    pathError)
                && !pathError)
            {
                asset = resolved.lexically_relative(root);
                line = location->line;
                column = location->column;
            }
        }

        if (!asset.empty()
            && ImGui::Button(
                line == 0
                    ? "Shaderを開く"
                    : "エラー箇所を開く"))
        {
            OpenCodeAsset(asset, line, column);
        }
        if (line != 0 && ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "%s (%u:%u)",
                PathToUtf8(asset).c_str(),
                line,
                std::max(column, 1u));
        }
        ImGui::PopID();
    }

    // 選択FBXのメタデータから編集用倍率を読み込みます。
    void EditorLayer::LoadModelInspectorDraft()
    {
        m_modelInspectorAsset = m_selectedAsset;
        m_modelInspectorLoaded = false;
        m_modelInspectorDirty = false;
        m_modelInspectorError.clear();
        m_modelImportScaleDraft = 1.0f;

        if (!IsFbxAsset(m_modelInspectorAsset))
        {
            return;
        }

        try
        {
            // モデルメタデータのパス
            const std::filesystem::path metaPath(
                m_graphics.Assets()
                    .ResolvePath(m_modelInspectorAsset)
                    .wstring()
                + L".meta");
            if (std::filesystem::is_regular_file(metaPath))
            {
                // メタデータの入力
                std::ifstream input(metaPath, std::ios::binary);
                if (input)
                {
                    // 読込済みのメタデータ
                    nlohmann::json document;
                    // 読込済みのメタデータ
                    input >> document;
                    m_modelImportScaleDraft =
                        static_cast<float>(
                            document.value(
                                "importScale",
                                1.0));
                }
            }
            m_modelInspectorLoaded = true;
        }
        // 読込・編集処理の例外
        catch (const std::exception& exception)
        {
            m_modelInspectorError = exception.what();
        }
    }

    // 選択FBXの倍率を編集・保存して共有モデルへ反映します。
    void EditorLayer::DrawModelAssetInspector()
    {
        if (m_modelInspectorAsset != m_selectedAsset)
        {
            LoadModelInspectorDraft();
        }

        // モデルのファイル名
        const std::string assetName = PathToUtf8(
            m_selectedAsset.filename());
        ImGui::SeparatorText("Model Asset (FBX)");
        ImGui::TextWrapped("%s", assetName.c_str());
        ImGui::TextDisabled(
            "%s",
            PathToUtf8(m_selectedAsset).c_str());

        if (!m_modelInspectorError.empty())
        {
            ImGui::TextColored(
                ImVec4{ 1.0f, 0.35f, 0.30f, 1.0f },
                "%s",
                m_modelInspectorError.c_str());
            if (ImGui::Button("再読込"))
            {
                LoadModelInspectorDraft();
            }
            return;
        }
        if (!m_modelInspectorLoaded)
        {
            LoadModelInspectorDraft();
            if (!m_modelInspectorLoaded)
            {
                return;
            }
        }

        if (m_modelInspectorDirty)
        {
            ImGui::TextColored(
                ImVec4{ 1.0f, 0.75f, 0.25f, 1.0f },
                "未保存の変更があります");
        }

        ImGui::SeparatorText("インポートスケール");
        ImGui::TextWrapped(
            "FBXファイル側の単位設定が実際のモデルサイズと"
            "食い違っている場合に、インポート時のスケールを"
            "補正できます（例: メートル単位で作られたモデルが"
            "誤ってセンチメートルとして書き出され、実寸の"
            "1/100でインポートされてしまう場合など）。"
            "ボーン・アニメーション付きモデルにも適用されます。");

        if (ImGui::DragFloat(
                "スケール",
                &m_modelImportScaleDraft,
                0.01f,
                0.0001f,
                10000.0f,
                "%.4f"))
        {
            m_modelImportScaleDraft = std::max(
                m_modelImportScaleDraft,
                0.0001f);
            m_modelInspectorDirty = true;
        }
        if (ImGui::Button(
                "100倍",
                ImVec2{ 88.0f, 0.0f }))
        {
            m_modelImportScaleDraft = 100.0f;
            m_modelInspectorDirty = true;
        }
        ImGui::SameLine();
        if (ImGui::Button(
                "既定(1.0)",
                ImVec2{ 88.0f, 0.0f }))
        {
            m_modelImportScaleDraft = 1.0f;
            m_modelInspectorDirty = true;
        }
        ImGui::TextDisabled(
            "cm→mの取り違えなら「100倍」を押してください。");

        // モデル倍率を保存して共有モデルを再読込します。
        const auto saveModelScale = [this]()
        {
            try
            {
                // モデルメタデータのパス
                const std::filesystem::path metaPath(
                    m_graphics.Assets()
                        .ResolvePath(m_selectedAsset)
                        .wstring()
                    + L".meta");
                // 保存するメタデータ
                nlohmann::json document;
                {
                    // 既存メタデータの入力
                    std::ifstream input(
                        metaPath,
                        std::ios::binary);
                    if (input)
                    {
                        // 保存するメタデータ
                        input >> document;
                    }
                }
                if (!document.is_object())
                {
                    document = nlohmann::json::object();
                }
                document["importScale"] =
                    m_modelImportScaleDraft;

                // メタデータの出力
                std::ofstream output(
                    metaPath,
                    std::ios::binary | std::ios::trunc);
                if (!output)
                {
                    throw std::runtime_error(
                        "モデルのメタデータを書き込めませんでした: "
                        + PathToUtf8(m_selectedAsset));
                }
                output << document.dump(2) << '\n';
                output.close();
                if (!output)
                {
                    throw std::runtime_error(
                        "モデルのメタデータを書き込めませんでした: "
                        + PathToUtf8(m_selectedAsset));
                }

                // 再読込に失敗しても、書込み済みの倍率は元に戻りません。
                ReloadSharedModel(m_selectedAsset);
                m_modelInspectorDirty = false;
                m_modelInspectorError.clear();
                SetStatus(
                    "インポートスケールを保存しました: "
                    + PathToUtf8(m_selectedAsset));
                return true;
            }
            // 保存・再読込処理の例外
            catch (const std::exception& exception)
            {
                m_modelInspectorError = exception.what();
                SetStatus(exception.what(), true);
                return false;
            }
        };

        ImGui::Separator();
        if (ImGui::Button(
                "保存",
                ImVec2{ 96.0f, 0.0f }))
        {
            static_cast<void>(saveModelScale());
        }
        ImGui::SameLine();
        if (ImGui::Button("変更を戻す"))
        {
            LoadModelInspectorDraft();
            SetStatus("インポートスケールの変更を戻しました");
        }
    }

    // シェーダーを選択します(label: 入力欄ID, shaderPath: 参照入出力, allowMaterialManifests: Material定義も含めるか)。
    bool EditorLayer::DrawShaderAssetSelector(
        const char* label,
        std::filesystem::path& shaderPath,
        const bool allowMaterialManifests)
    {
        // 選択可能なシェーダー一覧
        std::vector<std::filesystem::path> shaders;
        // シェーダー候補のパス
        for (const auto& asset : m_assetFiles)
        {
            // HLSL形式の候補か
            const bool legacyShader = IsShaderAsset(asset);
            if (!legacyShader
                && (!allowMaterialManifests
                    || !IsAssignableMaterialShaderAsset(
                        m_graphics.Assets(),
                        asset)))
            {
                continue;
            }

            // 標準描画・内部処理・エラー代替のHLSLは候補から除外します。
            if (legacyShader)
            {
                // 小文字化したファイル名
                const std::string filename = Lowercase(
                    LamaPon::PathToUtf8(asset.filename()));
                if (filename == "lamaponlit.hlsl"
                    || filename == "lamaponenvironment.hlsl"
                    || filename == "lamaponlightculling.hlsl"
                    || IsShaderErrorPlaceholder(asset))
                {
                    continue;
                }
            }
            shaders.push_back(asset);
        }
        // パスを大文字小文字を区別せず比較します(left: 左の候補, right: 右の候補)。
        std::ranges::sort(
            shaders,
            [](const auto& left, const auto& right)
            {
                return Lowercase(PathToUtf8(left))
                    < Lowercase(PathToUtf8(right));
            });

        // 現在のシェーダー表示
        const std::string preview = shaderPath.empty()
            ? "LamaPon Lit (Default)"
            : PathToUtf8(shaderPath);
        // 参照変更の有無
        bool changed = false;
        if (ImGui::BeginCombo(label, preview.c_str()))
        {
            // 標準シェーダーを選択中か
            const bool standardSelected = shaderPath.empty();
            if (ImGui::Selectable(
                    "LamaPon Lit (Default)",
                    standardSelected)
                && IsAssetSelectionChange(shaderPath, {}))
            {
                shaderPath.clear();
                changed = true;
            }
            if (standardSelected)
            {
                ImGui::SetItemDefaultFocus();
            }

            // 選択候補のシェーダー
            for (const auto& shader : shaders)
            {
                // 候補パスの表示
                const std::string shaderLabel =
                    PathToUtf8(shader);
                // 現在の選択候補か
                const bool selected = IsSameAssetReference(
                    shaderPath,
                    shader);
                if (ImGui::Selectable(
                        shaderLabel.c_str(),
                        selected)
                    && IsAssetSelectionChange(shaderPath, shader))
                {
                    shaderPath = shader;
                    changed = true;
                }
                if (selected)
                {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        return changed;
    }

    // テクスチャを選択します(label: 入力欄ID, texturePath: 参照入出力)。
    bool EditorLayer::DrawTextureAssetSelector(
        const char* label,
        std::filesystem::path& texturePath)
    {
        // 選択可能なテクスチャ一覧
        std::vector<std::filesystem::path> textures;
        // テクスチャ候補のパス
        for (const auto& asset : m_assetFiles)
        {
            if (IsTextureAsset(asset))
            {
                textures.push_back(asset);
            }
        }
        // パスを大文字小文字を区別せず比較します(left: 左の候補, right: 右の候補)。
        std::ranges::sort(
            textures,
            [](const auto& left, const auto& right)
            {
                return Lowercase(PathToUtf8(left))
                    < Lowercase(PathToUtf8(right));
            });

        // 現在のテクスチャ表示
        const std::string preview = texturePath.empty()
            ? "None"
            : PathToUtf8(texturePath);
        // 参照変更の有無
        bool changed = false;
        if (ImGui::BeginCombo(label, preview.c_str()))
        {
            // 未割当を選択中か
            const bool noneSelected = texturePath.empty();
            if (ImGui::Selectable("None", noneSelected))
            {
                texturePath.clear();
                changed = true;
            }
            if (noneSelected)
            {
                ImGui::SetItemDefaultFocus();
            }

            // 選択候補のテクスチャ
            for (const auto& texture : textures)
            {
                // 候補パスの表示
                const std::string textureLabel =
                    PathToUtf8(texture);
                // 現在の選択候補か
                const bool selected = IsSameAssetReference(
                    texturePath,
                    texture);
                if (ImGui::Selectable(
                        textureLabel.c_str(),
                        selected))
                {
                    texturePath = texture;
                    changed = true;
                }
                if (selected)
                {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        return changed;
    }

    // DDSキューブマップを選択します(label: 入力欄ID, cubemapPath: 参照入出力)。
    bool EditorLayer::DrawCubemapAssetSelector(
        const char* label,
        std::filesystem::path& cubemapPath)
    {
        // 現在のキューブマップ表示
        const std::string preview = cubemapPath.empty()
            ? "なし"
            : PathToUtf8(cubemapPath);
        // 参照変更の有無
        bool changed = false;
        if (!ImGui::BeginCombo(label, preview.c_str()))
        {
            return false;
        }

        // 未割当を選択中か
        const bool noneSelected = cubemapPath.empty();
        if (ImGui::Selectable("なし", noneSelected))
        {
            cubemapPath.clear();
            changed = true;
        }
        if (noneSelected)
        {
            ImGui::SetItemDefaultFocus();
        }

        // DDS候補のパス
        for (const auto& asset : m_assetFiles)
        {
            if (Lowercase(
                    PathToUtf8(asset.extension()))
                != ".dds")
            {
                continue;
            }

            // DDSのうちキューブマップだけを候補として表示します。
            try
            {
                // 読込済みのDDSテクスチャ
                const auto texture =
                    m_graphics.Assets().LoadTexture(asset);
                if (texture == nullptr || !texture->isCube)
                {
                    continue;
                }
            }
            catch (const std::exception&)
            {
                continue;
            }

            // 候補パスの表示
            const std::string assetLabel = PathToUtf8(asset);
            // 現在の選択候補か
            const bool selected = IsSameAssetReference(
                cubemapPath,
                asset);
            if (ImGui::Selectable(
                    assetLabel.c_str(),
                    selected))
            {
                cubemapPath = asset;
                changed = true;
            }
            if (selected)
            {
                ImGui::SetItemDefaultFocus();
            }
        }

        ImGui::EndCombo();
        return changed;
    }

    // 選択Materialをプレビューし、編集・保存・適用します。
    void EditorLayer::DrawMaterialAssetInspector()
    {
        if (m_materialInspectorAsset != m_selectedAsset)
        {
            LoadMaterialInspectorDraft();
        }

        // Materialのファイル名
        const std::string assetName = PathToUtf8(
            m_selectedAsset.filename());
        ImGui::SeparatorText("Material Asset");
        ImGui::TextWrapped("%s", assetName.c_str());
        ImGui::TextDisabled(
            "%s",
            PathToUtf8(m_selectedAsset).c_str());

        if (!m_materialInspectorError.empty())
        {
            ImGui::TextColored(
                ImVec4{ 1.0f, 0.35f, 0.30f, 1.0f },
                "%s",
                m_materialInspectorError.c_str());
            if (ImGui::Button("再読込"))
            {
                LoadMaterialInspectorDraft();
            }
            return;
        }
        if (!m_materialInspectorLoaded)
        {
            LoadMaterialInspectorDraft();
            if (!m_materialInspectorLoaded)
            {
                return;
            }
        }

        if (m_materialInspectorDirty)
        {
            ImGui::TextColored(
                ImVec4{ 1.0f, 0.75f, 0.25f, 1.0f },
                "未保存の変更があります");
        }

        ImGui::SeparatorText("Preview");
        // プレビューの辺の長さ
        const float previewSize = std::clamp(
            ImGui::GetContentRegionAvail().x,
            160.0f,
            300.0f);
        m_graphics.ResizeOffscreenTarget(
            m_materialPreviewRenderTarget,
            static_cast<std::uint32_t>(previewSize),
            static_cast<std::uint32_t>(previewSize));
        if (m_materialPreviewRenderTarget.IsValid())
        {
            // プレビューの左余白
            const float offset = std::max(
                (ImGui::GetContentRegionAvail().x - previewSize)
                    * 0.5f,
                0.0f);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + offset);
            ImGui::Image(
                m_editorGuiRenderer->DisplayTextureReference(
                    m_materialPreviewRenderTarget),
                ImVec2{ previewSize, previewSize });
        }
        if (m_materialPreviewRenderer != nullptr)
        {
            DrawShaderError(
                m_materialInspectorDraft.Shader(),
                m_materialPreviewRenderer->ShaderError(),
                "MaterialPreviewShaderError");
        }

        ImGui::BeginDisabled(m_playing);

        ImGui::SeparatorText("Surface");
        // 表面の基礎色
        auto baseColor =
            m_materialInspectorDraft.BaseColor();
        if (ImGui::ColorEdit4(
                "Base Color",
                &baseColor.x))
        {
            m_materialInspectorDraft.SetBaseColor(baseColor);
            m_materialInspectorDirty = true;
        }

        // 表面の粗さ
        float roughness =
            m_materialInspectorDraft.Roughness();
        if (ImGui::SliderFloat(
                "Roughness",
                &roughness,
                0.02f,
                1.0f,
                "%.2f"))
        {
            m_materialInspectorDraft.SetRoughness(roughness);
            m_materialInspectorDirty = true;
        }

        // 金属の割合
        float metallic =
            m_materialInspectorDraft.Metallic();
        if (ImGui::SliderFloat(
                "Metallic",
                &metallic,
                0.0f,
                1.0f,
                "%.2f"))
        {
            m_materialInspectorDraft.SetMetallic(metallic);
            m_materialInspectorDirty = true;
        }

        // 法線マップの強さ
        float normalStrength =
            m_materialInspectorDraft.NormalStrength();
        if (ImGui::SliderFloat(
                "Normal Strength",
                &normalStrength,
                0.0f,
                2.0f,
                "%.2f"))
        {
            m_materialInspectorDraft.SetNormalStrength(
                normalStrength);
            m_materialInspectorDirty = true;
        }

        // 基礎色テクスチャのパス
        auto albedoTexture =
            m_materialInspectorDraft.AlbedoTexture();
        if (DrawTextureAssetSelector(
                "Albedo Texture",
                albedoTexture))
        {
            m_materialInspectorDraft.SetAlbedoTexture(
                albedoTexture);
            m_materialInspectorDirty = true;
        }

        // 法線テクスチャのパス
        auto normalTexture =
            m_materialInspectorDraft.NormalTexture();
        if (DrawTextureAssetSelector(
                "Normal Map",
                normalTexture))
        {
            m_materialInspectorDraft.SetNormalTexture(
                normalTexture);
            m_materialInspectorDirty = true;
        }

        ImGui::SeparatorText("Shader");
        // 割当シェーダーのパス
        auto shaderPath =
            m_materialInspectorDraft.Shader();
        if (DrawShaderAssetSelector(
                "Shader##MaterialAsset",
                shaderPath,
                true))
        {
            m_materialInspectorDraft.SetShader(shaderPath);
            // 既定パラメーターを設定します(index: 項目番号, value: 設定値)。
            ApplyShaderPropertyDefaults(
                shaderPath,
                [this](
                    const std::size_t index,
                    const DirectX::XMFLOAT4& value)
                {
                    m_materialInspectorDraft.SetCustomParameter(
                        index,
                        value);
                });
            m_materialInspectorDirty = true;
        }
        ImGui::TextDisabled(
            "標準Litまたは作成済みのMaterial Shaderを選択します。");

        if (!m_materialInspectorDraft.Shader().empty())
        {
            if (ImGui::Button("Shaderを開く"))
            {
                OpenCodeAsset(
                    m_materialInspectorDraft.Shader());
            }
            ImGui::SameLine();
        }
        if (ImGui::Button("新規Shader..."))
        {
            OpenCreateShaderDialog(
                m_selectedAsset.parent_path());
        }

        if (!m_materialInspectorDraft.Shader().empty()
            && ImGui::TreeNodeEx(
                "Custom Parameters",
                ImGuiTreeNodeFlags_DefaultOpen))
        {
            // 独自パラメーターを編集します(index: 項目番号, value: 設定値, path: テクスチャの設定パス)。
            const auto edit = DrawCustomShaderParameters(
                m_materialInspectorDraft.Shader(),
                "MaterialAssetParameters",
                [this](const std::size_t index)
                {
                    return m_materialInspectorDraft
                        .CustomParameter(index);
                },
                [this](
                    const std::size_t index,
                    const DirectX::XMFLOAT4& value)
                {
                    m_materialInspectorDraft
                        .SetCustomParameter(index, value);
                },
                [this](const std::size_t index)
                {
                    return m_materialInspectorDraft
                        .CustomTexture(index);
                },
                [this](
                    const std::size_t index,
                    std::filesystem::path path)
                {
                    m_materialInspectorDraft
                        .SetCustomTexture(
                            index,
                            std::move(path));
                });
            if (edit.changed)
            {
                m_materialInspectorDirty = true;
            }
            ImGui::TreePop();
        }

        // Materialを保存して共有描画へ反映します。
        const auto saveMaterial = [this]()
        {
            try
            {
                SaveLitMaterialAsset(
                    m_graphics.Assets().ResolvePath(
                        m_selectedAsset),
                    m_materialInspectorDraft,
                    &m_graphics.Assets().Database());
                // 再読込に失敗しても、保存済みのMaterialは元に戻りません。
                ReloadSharedMaterial(m_selectedAsset);
                m_materialInspectorDirty = false;
                m_materialInspectorError.clear();
                SetStatus(
                    "Materialを保存しました: "
                    + PathToUtf8(m_selectedAsset));
                return true;
            }
            // 保存・再読込処理の例外
            catch (const std::exception& exception)
            {
                m_materialInspectorError = exception.what();
                SetStatus(exception.what(), true);
                return false;
            }
        };

        ImGui::Separator();
        if (ImGui::Button(
                "保存",
                ImVec2{ 96.0f, 0.0f }))
        {
            static_cast<void>(saveMaterial());
        }
        ImGui::SameLine();
        if (ImGui::Button("変更を戻す"))
        {
            LoadMaterialInspectorDraft();
            SetStatus("Materialの変更を戻しました");
        }

        // 適用先の選択オブジェクト
        auto* selectedObject =
            m_scene.FindGameObject(m_selectedObjectId);
        // Materialを適用可能か
        const bool canApply = selectedObject != nullptr
            && (selectedObject->GetComponent<
                    MeshRendererComponent>() != nullptr
                || selectedObject->GetComponent<
                    ModelRendererComponent>() != nullptr);
        ImGui::BeginDisabled(!canApply);
        if (ImGui::Button(
                m_materialInspectorDirty
                    ? "保存して選択オブジェクトへ適用"
                    : "選択オブジェクトへ適用",
                ImVec2{ -1.0f, 0.0f }))
        {
            if ((!m_materialInspectorDirty
                    || saveMaterial()))
            {
                AssignSelectedMaterial();
            }
        }
        ImGui::EndDisabled();
        if (!canApply)
        {
            ImGui::TextDisabled(
                "Mesh RendererまたはModel Rendererを持つオブジェクトを選択すると適用できます。");
        }

        ImGui::EndDisabled();
    }

    // 登録データ型のスキーマを借用します(typeName: 型名)。
    const std::string* EditorLayer::FindDataAssetSchema(
        const std::string_view typeName) const noexcept
    {
        // 現在のゲームモジュール
        const auto* host = GameModuleHost::Current();
        if (host == nullptr)
        {
            return nullptr;
        }
        // 登録済みのデータ型
        const auto* type = host->FindDataAssetType(typeName);
        return type != nullptr
            ? &type->schemaJson
            : nullptr;
    }

    // キャッシュ済みのデータ型名を返します(path: アセットパス)。
    std::string EditorLayer::DataAssetTypeOfFile(
        const std::filesystem::path& path) const
    {
        // 型名キャッシュの検索結果
        const auto found = m_dataAssetTypeByPath.find(
            Lowercase(PathToUtf8(path)));
        return found != m_dataAssetTypeByPath.end()
            ? found->second
            : std::string{};
    }

    // 条件に合うアセット参照を編集します(controlId: 入力欄ID, field: 項目定義, value: 参照パス入出力)。
    bool EditorLayer::DrawAssetReferenceField(
        const char* controlId,
        const nlohmann::json& field,
        std::string& value)
    {
        // 参照するアセット種別
        const std::string assetType =
            field.contains("assetType")
                && field.at("assetType").is_string()
            ? Lowercase(
                field.at("assetType").get<std::string>())
            : std::string{ "any" };
        // 参照するデータ型
        const std::string dataType = field.value(
            "dataType",
            std::string{});

        // 参照条件に合うか判定します(path: 候補パス)。
        const auto matches =
            [this, &assetType, &dataType](
                const std::filesystem::path& path)
            {
                if (assetType == "texture")
                {
                    return IsTextureAsset(path);
                }
                if (assetType == "prefab")
                {
                    return IsPrefabAsset(path);
                }
                if (assetType == "material")
                {
                    return IsMaterialAsset(path);
                }
                if (assetType == "scene")
                {
                    return IsSceneAsset(path);
                }
                if (assetType == "audio")
                {
                    return IsAudioAsset(path);
                }
                if (assetType == "animation")
                {
                    return IsAnimationAsset(path);
                }
                if (assetType == "animator")
                {
                    return IsAnimatorControllerAsset(path);
                }
                if (assetType == "model")
                {
                    return IsModelAsset(path);
                }
                if (assetType == "shader")
                {
                    return IsAssignableShaderAsset(path);
                }
                if (assetType == "font")
                {
                    // DirectWriteで読めるフォントファイルの拡張子
                    const auto extension = Lowercase(
                        PathToUtf8(path.extension()));
                    return extension == ".ttf"
                        || extension == ".otf"
                        || extension == ".ttc";
                }
                if (assetType == "data")
                {
                    return IsDataAsset(path)
                        && (dataType.empty()
                            || DataAssetTypeOfFile(path)
                                == dataType);
                }
                return true;
            };

        // 参照変更の有無
        bool changed = false;
        // 現在の参照パス表示
        const std::string preview = value.empty()
            ? std::string{ "なし" }
            : value;
        if (ImGui::BeginCombo(controlId, preview.c_str()))
        {
            if (ImGui::Selectable("なし", value.empty()))
            {
                value.clear();
                changed = true;
            }
            // 参照候補のアセット
            for (const auto& asset : m_assetFiles)
            {
                if (!matches(asset))
                {
                    continue;
                }
                // 候補パスの表示
                const auto label = PathToUtf8(asset);
                // 現在の選択候補か
                const bool selected = Lowercase(label)
                    == Lowercase(value);
                if (ImGui::Selectable(
                        label.c_str(),
                        selected))
                {
                    value = label;
                    changed = true;
                }
                if (selected)
                {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }

        if (ImGui::BeginDragDropTarget())
        {
            // ドロップしたアセット情報
            if (const ImGuiPayload* payload =
                    ImGui::AcceptDragDropPayload(AssetPayload))
            {
                // ドロップしたパス
                const auto dropped = PathFromUtf8(
                    static_cast<const char*>(payload->Data));
                if (matches(dropped))
                {
                    value = PathToUtf8(dropped);
                    changed = true;
                }
                else
                {
                    SetStatus(
                        "この欄には割り当てられない種類の"
                        "アセットです",
                        true);
                }
            }
            ImGui::EndDragDropTarget();
        }
        return changed;
    }

    // 選択データJSONを読み込み、編集するvaluesをオブジェクトへ補正します。
    void EditorLayer::LoadDataAssetInspectorDraft()
    {
        m_dataAssetInspectorAsset = m_selectedAsset;
        m_dataAssetInspectorDraft.reset();
        RefreshDataAssetJsonBuffer();
        m_dataAssetInspectorDirty = false;
        m_dataAssetInspectorError.clear();
        m_dataAssetInspectorTypeName.clear();

        if (!IsDataAsset(m_dataAssetInspectorAsset))
        {
            return;
        }

        try
        {
            // データアセットの内容
            const auto bytes =
                m_graphics.Assets().ReadFileBytes(
                    m_dataAssetInspectorAsset);
            // 編集するデータJSON
            auto document = nlohmann::json::object();
            if (!bytes.empty())
            {
                // JSON内容の先頭位置
                const auto* first =
                    reinterpret_cast<const char*>(
                        bytes.data());
                document = nlohmann::json::parse(
                    first,
                    first + bytes.size());
            }
            if (!document.is_object())
            {
                document = nlohmann::json::object();
            }
            if (!document.contains("values")
                || !document.at("values").is_object())
            {
                document["values"] =
                    nlohmann::json::object();
            }
            m_dataAssetInspectorTypeName = document.value(
                "type",
                std::string{});
            m_dataAssetInspectorDraft =
                std::make_unique<nlohmann::json>(
                    std::move(document));
            RefreshDataAssetJsonBuffer();
        }
        // 読込・編集処理の例外
        catch (const std::exception& exception)
        {
            m_dataAssetInspectorError = exception.what();
        }
    }

    // 編集用JSONを表示バッファへ写し、容量超過分を切り詰めます。
    void EditorLayer::RefreshDataAssetJsonBuffer()
    {
        m_dataAssetJsonBuffer.fill('\0');
        if (m_dataAssetInspectorDraft == nullptr)
        {
            return;
        }
        strncpy_s(
            m_dataAssetJsonBuffer.data(),
            m_dataAssetJsonBuffer.size(),
            m_dataAssetInspectorDraft->dump(2).c_str(),
            _TRUNCATE);
    }

    // Data Assetの下書きを保存し、成否を返します。
    bool EditorLayer::SaveDataAssetInspectorDraft()
    {
        if (m_dataAssetInspectorDraft == nullptr)
        {
            return false;
        }
        try
        {
            (*m_dataAssetInspectorDraft)["format"] =
                "LamaPonDataAsset";
            (*m_dataAssetInspectorDraft)["version"] = 1;
            (*m_dataAssetInspectorDraft)["type"] =
                m_dataAssetInspectorTypeName;

            // 保存先のデータパス
            const auto destination =
                m_graphics.Assets().ResolvePath(
                    m_dataAssetInspectorAsset);
            // データJSONの出力
            std::ofstream output(
                destination,
                std::ios::binary | std::ios::trunc);
            if (!output)
            {
                throw std::runtime_error(
                    "データアセットのファイルを開けませんでした");
            }
            output << m_dataAssetInspectorDraft->dump(2)
                   << '\n';
            output.close();
            if (!output)
            {
                throw std::runtime_error(
                    "データアセットを書き込めませんでした");
            }

            // 再生中のゲームが読み直せるよう、キャッシュを捨てます。
            m_graphics.Assets().Invalidate(
                m_dataAssetInspectorAsset);
            m_dataAssetTypeByPath.insert_or_assign(
                Lowercase(
                    PathToUtf8(m_dataAssetInspectorAsset)),
                m_dataAssetInspectorTypeName);
            m_dataAssetInspectorDirty = false;
            m_dataAssetInspectorError.clear();
            RefreshDataAssetJsonBuffer();
            SetStatus(
                "データアセットを保存しました: "
                + PathToUtf8(m_dataAssetInspectorAsset));
            return true;
        }
        // 失敗原因の詳細
        catch (const std::exception& exception)
        {
            m_dataAssetInspectorError = exception.what();
            SetStatus(exception.what(), true);
            return false;
        }
    }

    void EditorLayer::DrawDataAssetInspector()
    {
        if (m_dataAssetInspectorAsset != m_selectedAsset
            || (m_dataAssetInspectorDraft == nullptr
                && m_dataAssetInspectorError.empty()))
        {
            LoadDataAssetInspectorDraft();
        }

        ImGui::SeparatorText("データアセット");
        ImGui::TextWrapped(
            "%s",
            PathToUtf8(m_selectedAsset.filename()).c_str());
        ImGui::TextDisabled(
            "%s",
            PathToUtf8(m_selectedAsset).c_str());

        if (!m_dataAssetInspectorError.empty())
        {
            ImGui::TextColored(
                ImVec4{ 1.0f, 0.35f, 0.30f, 1.0f },
                "%s",
                m_dataAssetInspectorError.c_str());
            if (ImGui::Button("再読込"))
            {
                LoadDataAssetInspectorDraft();
            }
            return;
        }
        if (m_dataAssetInspectorDraft == nullptr)
        {
            return;
        }

        if (m_dataAssetInspectorDirty)
        {
            ImGui::TextColored(
                ImVec4{ 1.0f, 0.75f, 0.25f, 1.0f },
                "未保存の変更があります");
        }

        ImGui::BeginDisabled(m_playing);

        // 型。
        // 現在のゲームモジュール
        const auto* host = GameModuleHost::Current();
        // 選択中のデータ型表示
        const std::string typePreview =
            m_dataAssetInspectorTypeName.empty()
                ? std::string{ "（未設定）" }
                : m_dataAssetInspectorTypeName;
        if (ImGui::BeginCombo("型", typePreview.c_str()))
        {
            if (host != nullptr)
            {
                // 登録済みのデータ型
                for (const auto& type :
                    host->RegisteredDataAssets())
                {
                    // 現在の選択候補か
                    const bool selected = type.typeName
                        == m_dataAssetInspectorTypeName;
                    // 候補の型名表示
                    const std::string label =
                        type.displayName
                        + "  ("
                        + type.typeName
                        + ")";
                    if (ImGui::Selectable(
                            label.c_str(),
                            selected))
                    {
                        m_dataAssetInspectorTypeName =
                            type.typeName;
                        m_dataAssetInspectorDirty = true;
                    }
                    if (selected)
                    {
                        ImGui::SetItemDefaultFocus();
                    }
                }
            }
            ImGui::EndCombo();
        }

        // 借用するデータ型定義
        const auto* schema = FindDataAssetSchema(
            m_dataAssetInspectorTypeName);
        // 型別入力欄を表示できるか
        bool hasTypedSchema{};
        if (schema == nullptr)
        {
            ImGui::TextColored(
                ImVec4{ 1.0f, 0.55f, 0.25f, 1.0f },
                "型「%s」の宣言が見つかりません",
                m_dataAssetInspectorTypeName.c_str());
            ImGui::TextWrapped(
                "Game Moduleがまだビルドされていないか、"
                "LAMAPON_DATA_ASSETの宣言が消えています。"
                "下のJSONは直接編集できます。");
        }
        else
        {
            ImGui::SeparatorText("値");
            // 借用する編集対象の値
            auto& values =
                (*m_dataAssetInspectorDraft)["values"];
            // Scriptプロパティの編集結果
            const auto edit = DrawNativeScriptProperties(
                values,
                *schema,
                [this](
                    const char* controlId,
                    const nlohmann::json& field,
                    std::string& value)
                {
                    return DrawAssetReferenceField(
                        controlId,
                        field,
                        value);
                });
            hasTypedSchema = edit.hasSchema;
            if (!edit.error.empty())
            {
                ImGui::TextColored(
                    ImVec4{ 1.0f, 0.55f, 0.25f, 1.0f },
                    "Inspectorスキーマ: %s",
                    edit.error.c_str());
            }
            if (edit.changed)
            {
                m_dataAssetInspectorDirty = true;
            }
        }

        ImGui::Separator();
        if (ImGui::Button("保存", ImVec2{ 96.0f, 0.0f }))
        {
            static_cast<void>(SaveDataAssetInspectorDraft());
        }
        ImGui::SameLine();
        if (ImGui::Button("変更を戻す"))
        {
            LoadDataAssetInspectorDraft();
            SetStatus("データアセットの変更を戻しました");
        }

        // JSONを直接表示するか
        const bool showRawJson = !hasTypedSchema
            || ImGui::CollapsingHeader("詳細設定 (JSON)");
        if (showRawJson)
        {
            if (ImGui::InputTextMultiline(
                    "##DataAssetJson",
                    m_dataAssetJsonBuffer.data(),
                    m_dataAssetJsonBuffer.size(),
                    ImVec2{ -1.0f, 160.0f }))
            {
                try
                {
                    // 入力から解析したJSON
                    auto document = nlohmann::json::parse(
                        m_dataAssetJsonBuffer.data());
                    if (document.is_object())
                    {
                        if (!document.contains("values")
                            || !document.at("values")
                                .is_object())
                        {
                            document["values"] =
                                nlohmann::json::object();
                        }
                        m_dataAssetInspectorTypeName =
                            document.value(
                                "type",
                                m_dataAssetInspectorTypeName);
                        *m_dataAssetInspectorDraft =
                            std::move(document);
                        m_dataAssetInspectorDirty = true;
                        m_dataAssetInspectorError.clear();
                    }
                }
                catch (const std::exception&)
                {
                    // 入力途中は壊れたJSONになるため、ここでは何もしません（保存すると直前の正しい内容が書かれます）。
                }
            }
        }

        ImGui::EndDisabled();
    }

    const ShaderProperties& EditorLayer::ShaderPropertiesFor(
        const std::filesystem::path& shaderPath)
    {
        // 宣言なしの共通結果
        static const ShaderProperties empty;
        if (shaderPath.empty())
        {
            return empty;
        }

        // Manifest形式の定義か
        const bool manifestAsset =
            IsShaderManifestAsset(shaderPath);

        // シェーダーの実パス
        const auto resolved =
            m_graphics.Assets().ResolvePath(shaderPath);
        // 更新時刻の取得エラー
        std::error_code error;
        // 定義ファイルの更新時刻
        const auto writeTime =
            std::filesystem::last_write_time(resolved, error);
        if (error)
        {
            return empty;
        }

        // 実パスのキャッシュキー
        const auto key = resolved.wstring();
        // 既存の宣言キャッシュ
        const auto entry = m_shaderPropertiesCache.find(key);
        if (entry != m_shaderPropertiesCache.end()
            && entry->second.writeTime == writeTime)
        {
            return entry->second.properties;
        }

        // 保存し直されたら読み直します（Shaderのホットリロードと同じ感覚で、宣言の変更もすぐ反映されます）。
        // 読み直した宣言
        CachedShaderProperties cached;
        if (manifestAsset)
        {
            // シェーダーの定義
            ShaderAssetDesc manifest;
            // 定義の読込エラー
            std::string manifestError;
            if (LoadShaderAssetDesc(
                    m_graphics.Assets(),
                    shaderPath,
                    manifest,
                    manifestError))
            {
                cached.properties =
                    ConvertShaderManifestProperties(
                        manifest.properties);
            }
            else
            {
                cached.properties.declared = true;
                cached.properties.error =
                    std::move(manifestError);
            }
        }
        else
        {
            cached.properties = LoadShaderProperties(resolved);
        }
        cached.writeTime = writeTime;
        // 更新するキャッシュ項目
        auto& stored = m_shaderPropertiesCache[key];
        stored = std::move(cached);
        return stored.properties;
    }

    bool EditorLayer::DrawShaderKeywordToggles(
        const std::filesystem::path& shaderPath,
        const char* identifier,
        const ShaderKeywordSet& current,
        const std::function<void(ShaderKeywordSet)>& setter)
    {
        if (shaderPath.empty() || !setter)
        {
            return false;
        }
        // 借用するバリアント定義
        const auto& declaration =
            m_graphics.ShaderVariantsFor(shaderPath);
        if (!declaration.error.empty())
        {
            ImGui::TextColored(
                ImVec4{ 1.0f, 0.35f, 0.30f, 1.0f },
                "バリアント宣言の誤り: %s",
                declaration.error.c_str());
            return false;
        }
        if (declaration.Empty())
        {
            return false;
        }

        // キーワード変更の有無
        bool changed = false;
        ImGui::PushID(identifier);
        ImGui::SeparatorText("バリアント");
        // 変更後のキーワード集合
        auto next = current;
        // 排他的な選択グループ
        for (const auto& group : declaration.groups)
        {
            // 切替対象のキーワード
            for (const auto& keyword : group.keywords)
            {
                if (keyword.empty())
                {
                    // 「どれも立てない」枠はUIに出しません（全部のチェックを外した状態がそれです）。
                    continue;
                }
                // キーワードの有効状態
                bool enabled = next.IsEnabled(keyword);
                if (ImGui::Checkbox(
                        keyword.c_str(),
                        &enabled))
                {
                    if (enabled)
                    {
                        // 同じグループの他のキーワードは外します。
                        // 同一グループの候補
                        for (const auto& other :
                            group.keywords)
                        {
                            if (!other.empty())
                            {
                                next.Disable(other);
                            }
                        }
                        next.Enable(keyword);
                    }
                    else
                    {
                        next.Disable(keyword);
                    }
                    changed = true;
                }
            }
        }
        if (changed)
        {
            setter(next);
        }
        ImGui::TextDisabled(
            "組み合わせごとに別々にコンパイルされます"
            "（現在%zu通り）",
            declaration.VariantCount());
        ImGui::PopID();
        return changed;
    }

    void EditorLayer::ApplyShaderPropertyDefaults(
        const std::filesystem::path& shaderPath,
        const std::function<void(
            std::size_t,
            const DirectX::XMFLOAT4&)>& setter)
    {
        if (shaderPath.empty() || !setter)
        {
            return;
        }
        // 借用するパラメーター定義
        const auto& properties =
            ShaderPropertiesFor(shaderPath);
        if (!properties.declared
            || !properties.error.empty())
        {
            return;
        }
        // 宣言のある枠だけを、0から組み立て直して書き込みます。
        // 枠ごとの既定値
        std::array<
            DirectX::XMFLOAT4,
            LitMaterial::CustomParameterCount> values{};
        // 既定値を設定した枠
        std::array<
            bool,
            LitMaterial::CustomParameterCount> touched{};
        // パラメーターの定義
        for (const auto& field : properties.fields)
        {
            if (!field.defaultValue.has_value()
                || field.parameterIndex >= values.size())
            {
                continue;
            }
            // 設定する値の先頭成分
            float* const target =
                &values[field.parameterIndex].x;
            // 設定する成分の添字
            for (std::size_t component = 0;
                component < field.componentCount;
                ++component)
            {
                target[field.components[component]] =
                    (*field.defaultValue)[component];
            }
            touched[field.parameterIndex] = true;
        }
        // 設定する枠の番号
        for (std::size_t index = 0;
            index < values.size();
            ++index)
        {
            if (touched[index])
            {
                setter(index, values[index]);
            }
        }
    }

    // 宣言済みShader欄を編集します(shaderPath: Shader, identifier: UI識別子, getter/setter: 値操作, textureGetter/textureSetter: テクスチャ操作)。
    ShaderPropertyEditResult
        EditorLayer::DrawCustomShaderParameters(
        const std::filesystem::path& shaderPath,
        const char* identifier,
        const std::function<
            DirectX::XMFLOAT4(std::size_t)>& getter,
        const std::function<void(
            std::size_t,
            const DirectX::XMFLOAT4&)>& setter,
        const std::function<
            std::filesystem::path(std::size_t)>&
            textureGetter,
        const std::function<void(
            std::size_t,
            std::filesystem::path)>& textureSetter)
    {
        // パラメーターの編集結果
        ShaderPropertyEditResult result;
        ImGui::PushID(identifier);

        // 借用するパラメーター定義
        const auto& properties =
            ShaderPropertiesFor(shaderPath);
        if (!properties.error.empty())
        {
            ImGui::TextWrapped(
                "Shaderのパラメーター宣言に誤りがあります: %s",
                properties.error.c_str());
        }

        if (properties.error.empty()
            && properties.declared
            && !properties.fields.empty())
        {
            // パラメーターの添字
            for (std::size_t index = 0;
                index < properties.fields.size();
                ++index)
            {
                // パラメーターの定義
                const auto& field = properties.fields[index];
                // 編集する枠の値
                auto parameter =
                    getter(field.parameterIndex);
                // 編集する枠の先頭成分
                float* const values = &parameter.x;

                // 入力欄で編集する成分
                std::array<float, 4> editing{};
                // 編集する成分の添字
                for (std::size_t component = 0;
                    component < field.componentCount;
                    ++component)
                {
                    editing[component] =
                        values[field.components[component]];
                }

                ImGui::PushID(static_cast<int>(index));
                if (field.kind
                    == ShaderPropertyKind::Texture)
                {

                    // 現在のテクスチャパス
                    const auto current = textureGetter
                        ? textureGetter(
                            field.parameterIndex)
                        : std::filesystem::path{};
                    ImGui::TextWrapped(
                        "%s: %s",
                        field.name.c_str(),
                        current.empty()
                            ? "未設定（白）"
                            : PathToUtf8(current).c_str());
                    // テクスチャドロップ欄ID
                    const std::string dropLabel =
                        "画像をここへドロップ##CustomTexture"
                        + std::to_string(index);
                    ImGui::Button(
                        dropLabel.c_str(),
                        ImVec2{ -1.0f, 0.0f });
                    if (ImGui::BeginDragDropTarget())
                    {
                        // ドロップしたアセット情報
                        if (const ImGuiPayload* payload =
                            ImGui::AcceptDragDropPayload(
                                AssetPayload))
                        {
                            // ドロップしたパス
                            const auto dropped =
                                PathFromUtf8(
                                    static_cast<
                                        const char*>(
                                            payload->Data));
                            if (IsTextureAsset(dropped)
                                && textureSetter)
                            {
                                textureSetter(
                                    field.parameterIndex,
                                    dropped);
                                result.Observe(true, true);
                            }
                        }
                        ImGui::EndDragDropTarget();
                    }
                    if (IsTextureAsset(m_selectedAsset)
                        && textureSetter
                        && ImGui::Button(
                            "選択中の画像を割り当て"))
                    {
                        textureSetter(
                            field.parameterIndex,
                            m_selectedAsset);
                        result.Observe(true, true);
                    }
                    if (!current.empty()
                        && textureSetter)
                    {
                        ImGui::SameLine();
                        if (ImGui::Button("解除"))
                        {
                            textureSetter(
                                field.parameterIndex,
                                {});
                            result.Observe(true, true);
                        }
                    }
                    ImGui::PopID();
                    continue;
                }
                // 項目の変更有無
                bool fieldChanged = false;
                switch (field.kind)
                {
                case ShaderPropertyKind::Color:
                    fieldChanged =
                        field.componentCount >= 4
                            ? ImGui::ColorEdit4(
                                field.name.c_str(),
                                editing.data())
                            : ImGui::ColorEdit3(
                                field.name.c_str(),
                                editing.data());
                    break;
                case ShaderPropertyKind::Boolean:
                {
                    // 真偽値の有効状態
                    bool enabled = editing[0] >= 0.5f;
                    fieldChanged = ImGui::Checkbox(
                        field.name.c_str(),
                        &enabled);
                    editing[0] = enabled ? 1.0f : 0.0f;
                    break;
                }
                case ShaderPropertyKind::Vector:
                    // 宣言された成分数だけ編集欄を出します。
                    fieldChanged = field.componentCount >= 4
                        ? ImGui::DragFloat4(
                            field.name.c_str(),
                            editing.data(),
                            0.01f)
                        : (field.componentCount == 3
                            ? ImGui::DragFloat3(
                                field.name.c_str(),
                                editing.data(),
                                0.01f)
                            : ImGui::DragFloat2(
                                field.name.c_str(),
                                editing.data(),
                                0.01f));
                    break;
                case ShaderPropertyKind::Float:
                default:
                    fieldChanged = field.hasRange
                        ? ImGui::SliderFloat(
                            field.name.c_str(),
                            editing.data(),
                            field.minimum,
                            field.maximum,
                            "%.3f")
                        : ImGui::DragFloat(
                            field.name.c_str(),
                            editing.data(),
                            0.01f);
                    break;
                }
                // 項目編集の確定有無
                const bool fieldCommitted =
                    ImGui::IsItemDeactivatedAfterEdit();
                ImGui::PopID();
                result.Observe(fieldChanged, fieldCommitted);

                if (fieldChanged)
                {
                    // 編集する成分の添字
                    for (std::size_t component = 0;
                        component < field.componentCount;
                        ++component)
                    {
                        values[field.components[component]] =
                            editing[component];
                    }
                    setter(field.parameterIndex, parameter);
                }
            }

            if (ImGui::Button("既定値に戻す"))
            {
                // パラメーターの定義
                for (const auto& field : properties.fields)
                {
                    if (!field.defaultValue.has_value())
                    {
                        continue;
                    }
                    // 編集する枠の値
                    auto parameter =
                        getter(field.parameterIndex);
                    // 編集する枠の先頭成分
                    float* const values = &parameter.x;
                    // 編集する成分の添字
                    for (std::size_t component = 0;
                        component < field.componentCount;
                        ++component)
                    {
                        values[field.components[component]] =
                            (*field.defaultValue)[component];
                    }
                    setter(field.parameterIndex, parameter);
                }
                result.Observe(true, true);
            }
            ImGui::SameLine();
            ImGui::TextDisabled(
                "Shaderの宣言から生成");
        }
        else
        {
            // 宣言が無いShaderは従来どおり生のfloat4を編集します。
            // パラメーターの添字
            for (std::size_t index = 0;
                index < LitMaterial::CustomParameterCount;
                ++index)
            {
                // 編集する枠の値
                auto parameter = getter(index);
                // 未宣言枠の表示名
                const std::string label =
                    "Parameter "
                    + std::to_string(index + 1);
                // 項目の変更有無
                const bool fieldChanged = ImGui::DragFloat4(
                    label.c_str(),
                    &parameter.x,
                    0.01f);
                // 項目編集の確定有無
                const bool fieldCommitted =
                    ImGui::IsItemDeactivatedAfterEdit();
                result.Observe(fieldChanged, fieldCommitted);
                if (fieldChanged)
                {
                    setter(index, parameter);
                }
            }
            if (!properties.declared)
            {
                ImGui::TextDisabled(
                    "Shaderへ LAMAPON_PROPERTIES を書くと、"
                    "名前付きの調整UIになります");
            }
        }

        ImGui::PopID();
        return result;
    }

    RenderTexturePickerResult
        EditorLayer::DrawRenderTexturePicker(
            const char* id,
            const std::string& current)
    {
        // 描画先の編集結果
        RenderTexturePickerResult result;
        ImGui::PushID(id);

        // 描画先名の入力バッファ
        std::array<char, 64> buffer{};
        strncpy_s(
            buffer.data(),
            buffer.size(),
            current.c_str(),
            _TRUNCATE);
        if (ImGui::InputTextWithHint(
                "Render Texture",
                "Cameraの描画先名（空で通常テクスチャ）",
                buffer.data(),
                buffer.size()))
        {
            result.value = std::string{ buffer.data() };
        }
        if (ImGui::IsItemDeactivatedAfterEdit())
        {
            result.commit = true;
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "Cameraの「描画先（Render Texture）」に付けた名前を"
                "入れると、そのカメラの映像を表示します"
                "（ミニマップ・防犯カメラ・装備プレビュー）");
        }


        // 重複を除いた描画先一覧
        std::vector<std::string> names;
        // カメラを探すオブジェクト
        for (const auto& gameObject : m_scene.GameObjects())
        {
            // オブジェクトのカメラ
            const auto* camera =
                gameObject->GetComponent<CameraComponent>();
            if (camera == nullptr
                || !camera->RendersToTexture())
            {
                continue;
            }
            if (std::ranges::find(
                    names,
                    camera->TargetTexture())
                == names.end())
            {
                names.push_back(
                    camera->TargetTexture());
            }
        }
        if (names.empty())
        {
            ImGui::TextDisabled(
                "描画先を設定したCameraがありません");
        }
        else if (ImGui::BeginCombo(
            "Cameraから選ぶ",
            current.empty()
                ? "(未指定)"
                : current.c_str()))
        {
            if (ImGui::Selectable(
                "(未指定)",
                current.empty()))
            {
                result.value = std::string{};
                result.commit = true;
            }
            // 選択候補の描画先名
            for (const auto& name : names)
            {
                if (ImGui::Selectable(
                    name.c_str(),
                    name == current))
                {
                    result.value = name;
                    result.commit = true;
                }
            }
            ImGui::EndCombo();
        }

        ImGui::PopID();
        return result;
    }

    void EditorLayer::DrawSceneSettingsPanels()
    {
        if (m_sceneEnvironmentOpen)
        {
            ImGui::SetNextWindowSize(
                ImVec2{ 430.0f, 680.0f },
                ImGuiCond_FirstUseEver);

            // 環境ウィンドウの表示フラグ
            constexpr ImGuiWindowFlags environmentFlags =
                ImGuiWindowFlags_NoCollapse;
            // 環境ウィンドウの表示状態
            const bool environmentVisible = ImGui::Begin(
                "シーン環境",
                &m_sceneEnvironmentOpen,
                environmentFlags);
            if (environmentVisible)
            {
                ImGui::BeginDisabled(m_playing);

                // 環境光の色
                auto ambientColor = m_scene.AmbientLightColor();
                if (ImGui::ColorEdit3(
                    "環境光カラー",
                    &ambientColor.x))
                {
                    m_scene.SetAmbientLightColor(ambientColor);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 環境光の強度
                float ambientIntensity =
                    m_scene.AmbientLightIntensity();
                if (ImGui::SliderFloat(
                    "環境光の強度",
                    &ambientIntensity,
                    0.0f,
                    4.0f,
                    "%.2f"))
                {
                    m_scene.SetAmbientLightIntensity(
                        ambientIntensity);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                ImGui::TextDisabled(
                    "3Dレンダラー共通。2D描画には影響しません。");

                ImGui::SeparatorText("描画カリング");
                // 視錐台カリング設定
                bool frustumCulling =
                    m_scene.FrustumCullingEnabled();
                if (ImGui::Checkbox(
                    "Frustum Culling",
                    &frustumCulling))
                {
                    m_scene.SetFrustumCullingEnabled(
                        frustumCulling);
                    RecordHistory();
                }
                // 遮蔽カリング設定
                bool occlusionCulling =
                    m_scene.OcclusionCullingEnabled();
                if (ImGui::Checkbox(
                    "Occlusion Culling",
                    &occlusionCulling))
                {
                    m_scene.SetOcclusionCullingEnabled(
                        occlusionCulling);
                    RecordHistory();
                }
                // 現在の可視性統計
                const auto& visibility =
                    m_scene.VisibilityStats();
                ImGui::Text(
                    "表示 %zu / %zu  LOD %zu",
                    visibility.visibleRendererCount,
                    visibility.rendererCount,
                    visibility.lodCulledCount);
                ImGui::TextDisabled(
                    "視錐台外 %zu  遮蔽 %zu  LOD Group %zu",
                    visibility.frustumCulledCount,
                    visibility.occlusionCulledCount,
                    visibility.lodGroupCount);

                ImGui::SeparatorText("物理 Broad Phase");
                // 物理空間の区画幅
                float cellSize =
                    m_scene.PhysicsBroadPhaseCellSize();
                if (ImGui::DragFloat(
                    "セルサイズ",
                    &cellSize,
                    0.25f,
                    0.25f,
                    100.0f,
                    "%.2f"))
                {
                    m_scene.SetPhysicsBroadPhaseCellSize(
                        cellSize);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                ImGui::SeparatorText("Skybox");
                // 編集中のSkybox設定
                auto sky = m_scene.Sky();
                if (ImGui::Checkbox(
                    "空を表示",
                    &sky.enabled))
                {
                    m_scene.SetSkySettings(sky);
                    RecordHistory();
                }
                if (ImGui::ColorEdit3(
                    "空の上部",
                    &sky.topColor.x,
                    ImGuiColorEditFlags_Float))
                {
                    m_scene.SetSkySettings(sky);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::ColorEdit3(
                    "地平線",
                    &sky.horizonColor.x,
                    ImGuiColorEditFlags_Float))
                {
                    m_scene.SetSkySettings(sky);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::ColorEdit3(
                    "空の下部",
                    &sky.groundColor.x,
                    ImGuiColorEditFlags_Float))
                {
                    m_scene.SetSkySettings(sky);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "空の明るさ",
                    &sky.intensity,
                    0.0f,
                    8.0f,
                    "%.2f"))
                {
                    m_scene.SetSkySettings(sky);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();

                {
                    // 編集中のキューブマップパス
                    std::array<char, 512> cubemapBuffer{};
                    strncpy_s(
                        cubemapBuffer.data(),
                        cubemapBuffer.size(),
                        PathToUtf8(sky.cubemapPath).c_str(),
                        _TRUNCATE);

                    // DDSを読み込み、キューブマップ形式か検証します(candidate: 候補パス, error: 検証エラー出力)。
                    const auto validateCubemap =
                        [this](
                            const std::filesystem::path& candidate,
                            std::string& error)
                        {
                            if (candidate.empty())
                            {
                                error.clear();
                                return true;
                            }
                            if (Lowercase(
                                    PathToUtf8(
                                        candidate.extension()))
                                != ".dds")
                            {
                                error =
                                    "SkyboxにはキューブマップDDSを"
                                    "指定してください";
                                return false;
                            }
                            if (!m_graphics.Assets().FileExists(
                                    candidate))
                            {
                                error =
                                    "キューブマップが見つかりません: "
                                    + PathToUtf8(candidate);
                                return false;
                            }
                            try
                            {
                                // 候補パスから読み込んだテクスチャ
                                const auto texture =
                                    m_graphics.Assets().LoadTexture(
                                        candidate);
                                if (texture == nullptr
                                    || !texture->isCube)
                                {
                                    error =
                                        "キューブマップではありません: "
                                        + PathToUtf8(candidate);
                                    return false;
                                }
                            }
                            // 失敗原因の詳細
                            catch (const std::exception& exception)
                            {
                                error =
                                    "キューブマップを読み込めません: "
                                    + PathToUtf8(candidate)
                                    + " ("
                                    + exception.what()
                                    + ")";
                                return false;
                            }
                            error.clear();
                            return true;
                        };

                    // 有効なキューブマップをSkyboxへ適用します(candidate: 適用するパス)。
                    const auto applyCubemap =
                        [&](std::filesystem::path candidate)
                        {
                            candidate = candidate.empty()
                                ? std::filesystem::path{}
                                : candidate.lexically_normal();
                            // キューブマップ検証のエラー
                            std::string error;
                            if (!validateCubemap(candidate, error))
                            {
                                m_skyboxValidationError = error;
                                SetStatus(error, true);
                                return false;
                            }
                            sky.cubemapPath = candidate;
                            m_scene.SetSkySettings(sky);
                            m_skyboxValidationPath = candidate;
                            m_skyboxValidationError.clear();
                            RecordHistory();
                            SetStatus(
                                candidate.empty()
                                    ? "Skyboxのキューブマップを解除しました"
                                    : "Skyboxへキューブマップを設定しました");
                            return true;
                        };

                    if (m_skyboxValidationPath
                        != sky.cubemapPath)
                    {
                        m_skyboxValidationPath = sky.cubemapPath;
                        m_skyboxValidationError.clear();
                        if (!validateCubemap(
                                sky.cubemapPath,
                                m_skyboxValidationError))
                        {
                            SetStatus(
                                m_skyboxValidationError,
                                true);
                        }
                    }

                    if (ImGui::InputTextWithHint(
                            "キューブマップ(.dds)",
                            "assets相対パス（空で単色空）",
                            cubemapBuffer.data(),
                            cubemapBuffer.size()))
                    {
                        // 入力欄の編集中は反映せず、編集確定時に検証して適用します。
                    }
                    if (ImGui::IsItemDeactivatedAfterEdit())
                    {
                        applyCubemap(
                            PathFromUtf8(cubemapBuffer.data()));
                    }

                    // Cubemap選択の編集中パス
                    auto selectedCubemap = sky.cubemapPath;
                    if (DrawCubemapAssetSelector(
                            "アセットから選択",
                            selectedCubemap))
                    {
                        applyCubemap(std::move(selectedCubemap));
                    }

                    // 選択中アセットがDDSか
                    const bool selectedDds =
                        !m_selectedAsset.empty()
                        && Lowercase(
                            PathToUtf8(
                                m_selectedAsset.extension()))
                            == ".dds";
                    ImGui::BeginDisabled(!selectedDds);
                    if (ImGui::Button(
                            "選択中のDDSをSkyboxへ設定"))
                    {
                        applyCubemap(m_selectedAsset);
                    }
                    ImGui::EndDisabled();

                    ImGui::Button(
                        "キューブマップDDSをここへドロップ",
                        ImVec2{ -1.0f, 0.0f });
                    if (ImGui::BeginDragDropTarget())
                    {
                        // ドロップしたアセット情報
                        if (const ImGuiPayload* payload =
                                ImGui::AcceptDragDropPayload(
                                    AssetPayload))
                        {
                            applyCubemap(PathFromUtf8(
                                static_cast<const char*>(
                                    payload->Data)));
                        }
                        ImGui::EndDragDropTarget();
                    }

                    if (!m_skyboxValidationError.empty())
                    {
                        ImGui::TextColored(
                            ImVec4{ 1.0f, 0.35f, 0.30f, 1.0f },
                            "%s",
                            m_skyboxValidationError.c_str());
                    }
                    if (ImGui::SliderFloat(
                        "IBL強度",
                        &sky.iblIntensity,
                        0.0f,
                        4.0f,
                        "%.2f"))
                    {
                        m_scene.SetSkySettings(sky);
                    }
                    if (ImGui::IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }
                    ImGui::TextDisabled(
                        "キューブマップDDSを設定すると空と"
                        "環境反射（IBL）に使われます");
                }

                if (ImGui::Checkbox(
                    "朝昼夜（Directional Lightの向きで変える）",
                    &sky.sunDriven))
                {
                    m_scene.SetSkySettings(sky);
                    RecordHistory();
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "Directional Lightを回すだけで、"
                        "夜明け→昼→夕焼け→夜と変わります。\n"
                        "空の3色と環境光は太陽の高度から自動で"
                        "決まるようになり、上の色設定は使われ"
                        "ません。\n"
                        "空には太陽そのものも描かれます"
                        "（大きさはライトの「見かけの大きさ」）。");
                }
                if (sky.sunDriven)
                {
                    ImGui::TextDisabled(
                        "X回転が高度です。-90度で真上（正午）、"
                        "0度で地平線、+90度で真下（真夜中）。");
                }

                ImGui::SeparatorText("Fog");
                // 編集中のフォグ設定
                auto fog = m_scene.Fog();
                if (ImGui::Checkbox(
                    "フォグを有効化",
                    &fog.enabled))
                {
                    m_scene.SetFogSettings(fog);
                    RecordHistory();
                }
                if (ImGui::ColorEdit3(
                    "フォグ色",
                    &fog.color.x,
                    ImGuiColorEditFlags_Float))
                {
                    m_scene.SetFogSettings(fog);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::DragFloat(
                    "開始距離",
                    &fog.startDistance,
                    0.25f,
                    0.0f,
                    100000.0f,
                    "%.2f"))
                {
                    m_scene.SetFogSettings(fog);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::DragFloat(
                    "終了距離",
                    &fog.endDistance,
                    0.25f,
                    fog.startDistance + 0.01f,
                    100000.0f,
                    "%.2f"))
                {
                    m_scene.SetFogSettings(fog);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::DragFloat(
                    "フォグ密度",
                    &fog.density,
                    0.001f,
                    0.0f,
                    10.0f,
                    "%.3f"))
                {
                    m_scene.SetFogSettings(fog);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();

                ImGui::SeparatorText(
                    "SSAO");
                // SSAO設定の編集中コピー
                auto occlusion = m_scene.AmbientOcclusion();
                if (ImGui::Checkbox(
                    "SSAOを有効化",
                    &occlusion.enabled))
                {
                    m_scene.SetAmbientOcclusionSettings(
                        occlusion);
                    RecordHistory();
                }
                if (ImGui::IsItemHovered())
                {

                    ImGui::SetTooltip(
                        "物が接している隙間や角を暗くして、接地感を"
                        "出します。深度だけから計算する軽量な方式です");
                }
                if (ImGui::SliderFloat(
                    "陰りを探す距離",
                    &occlusion.radius,
                    0.05f,
                    3.0f,
                    "%.2f m"))
                {
                    m_scene.SetAmbientOcclusionSettings(
                        occlusion);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "陰りの濃さ",
                    &occlusion.strength,
                    0.0f,
                    1.0f,
                    "%.2f"))
                {
                    m_scene.SetAmbientOcclusionSettings(
                        occlusion);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (!m_graphics.Settings()
                    .ambientOcclusionEnabled)
                {
                    ImGui::TextDisabled(
                        "グラフィック品質でSSAOが無効です"
                        "（High以上、またはCustomで有効化）");
                }

                ImGui::SeparatorText(
                    "TAA（時間的アンチエイリアス）");
                // 編集中の時間AA設定
                auto temporal =
                    m_scene.TemporalAntiAliasing();
                if (ImGui::Checkbox(
                    "TAAを有効化",
                    &temporal.enabled))
                {
                    m_scene
                        .SetTemporalAntiAliasingSettings(
                            temporal);
                    RecordHistory();
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "毎フレーム少しずらして描き、前フレームと"
                        "混ぜて輪郭のギザギザを消します。1枚のなかで"
                        "平均を取るMSAAより安く、テクスチャの"
                        "ちらつきにも効きます");
                }
                if (ImGui::SliderFloat(
                    "前フレームを残す比率",
                    &temporal.historyWeight,
                    0.0f,
                    0.98f,
                    "%.2f"))
                {
                    m_scene
                        .SetTemporalAntiAliasingSettings(
                            temporal);
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "上げるほど滑らかになりますが、動きに対して"
                        "眠く（残像っぽく）なります");
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "ずらす量",
                    &temporal.jitterScale,
                    0.0f,
                    2.0f,
                    "%.2f px"))
                {
                    m_scene
                        .SetTemporalAntiAliasingSettings(
                            temporal);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "履歴を許す幅",
                    &temporal.clampTolerance,
                    0.0f,
                    8.0f,
                    "%.2f"))
                {
                    m_scene
                        .SetTemporalAntiAliasingSettings(
                            temporal);
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "小さいほど前フレームを捨てやすく、動く物の"
                        "にじみが減る代わりにギザギザ取りも弱く"
                        "なります");
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (temporal.enabled
                    && m_graphics.Settings()
                        .antiAliasingEnabled)
                {
                    ImGui::TextDisabled(
                        "FXAAも有効です。二重にかかるので"
                        "どちらかを切るのがおすすめ");
                }

                ImGui::SeparatorText(
                    "SSR（画面空間反射）");
                // 編集中の画面反射設定
                auto reflection =
                    m_scene.ScreenSpaceReflection();
                if (ImGui::Checkbox(
                    "画面空間反射を有効化",
                    &reflection.enabled))
                {
                    m_scene
                        .SetScreenSpaceReflectionSettings(
                            reflection);
                    RecordHistory();
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "濡れた床や磨いた金属に、周りの景色を映します。"
                        "映せるのは画面に写っているものだけです"
                        "（画面の外や物の裏側は情報がありません）。"
                        "足りない分はリフレクションプローブやSkyの"
                        "環境反射へ戻します");
                }
                if (ImGui::SliderFloat(
                    "反射の強さ",
                    &reflection.intensity,
                    0.0f,
                    1.0f,
                    "%.2f"))
                {
                    m_scene
                        .SetScreenSpaceReflectionSettings(
                            reflection);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "映る距離",
                    &reflection.maximumDistance,
                    0.5f,
                    100.0f,
                    "%.1f m"))
                {
                    m_scene
                        .SetScreenSpaceReflectionSettings(
                            reflection);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                // 画面反射のサンプル数
                int reflectionSteps = static_cast<int>(
                    reflection.stepCount);
                if (ImGui::SliderInt(
                    "レイのサンプル数",
                    &reflectionSteps,
                    4,
                    128))
                {
                    reflection.stepCount =
                        static_cast<std::uint32_t>(
                            std::max(reflectionSteps, 1));
                    m_scene
                        .SetScreenSpaceReflectionSettings(
                            reflection);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "物の厚み",
                    &reflection.thickness,
                    0.01f,
                    5.0f,
                    "%.2f m"))
                {
                    m_scene
                        .SetScreenSpaceReflectionSettings(
                            reflection);
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "小さすぎると反射が途中で水平に切れ、"
                        "大きすぎると物の裏の床にも映り込みます。"
                        "既定の1.2mは人間サイズの物を想定した値です。"
                        "手すりや板のような薄い物ばかりの場面では"
                        "下げてください");
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "掛ける粗さの上限",
                    &reflection.roughnessCutoff,
                    0.0f,
                    1.0f,
                    "%.2f"))
                {
                    m_scene
                        .SetScreenSpaceReflectionSettings(
                            reflection);
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "これより粗い面には掛けません。ざらざらした面の"
                        "反射はぼやけていて、1本のレイでは表せない"
                        "ためです");
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();

                ImGui::SeparatorText(
                    "ベイクした間接光（GI）");
                // 編集中の間接光設定
                auto bakedGi =
                    m_scene.BakedGlobalIllumination();
                if (ImGui::Checkbox(
                    "間接光を有効化",
                    &bakedGi.enabled))
                {
                    m_scene
                        .SetBakedGlobalIlluminationSettings(
                            bakedGi);
                    RecordHistory();
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "シーンへ格子状のプローブを敷いて周囲の光を"
                        "焼き、場所ごとに違う環境光にします。赤い壁の"
                        "そばの床がほんのり赤くなる、はね返りの光が"
                        "出ます。設定したら下のベイクを押してください");
                }
                // 間接光範囲の中心
                float bakedGiCenter[3]{
                    bakedGi.center.x,
                    bakedGi.center.y,
                    bakedGi.center.z };
                if (ImGui::DragFloat3(
                    "範囲の中心",
                    bakedGiCenter,
                    0.25f))
                {
                    bakedGi.center = {
                        bakedGiCenter[0],
                        bakedGiCenter[1],
                        bakedGiCenter[2] };
                    m_scene
                        .SetBakedGlobalIlluminationSettings(
                            bakedGi);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                // 間接光範囲の大きさ
                float bakedGiSize[3]{
                    bakedGi.size.x,
                    bakedGi.size.y,
                    bakedGi.size.z };
                if (ImGui::DragFloat3(
                    "範囲の大きさ",
                    bakedGiSize,
                    0.25f,
                    0.1f,
                    10000.0f))
                {
                    bakedGi.size = {
                        bakedGiSize[0],
                        bakedGiSize[1],
                        bakedGiSize[2] };
                    m_scene
                        .SetBakedGlobalIlluminationSettings(
                            bakedGi);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                // 間接光格子の分割数
                int bakedGiResolution[3]{
                    static_cast<int>(bakedGi.resolutionX),
                    static_cast<int>(bakedGi.resolutionY),
                    static_cast<int>(bakedGi.resolutionZ) };
                if (ImGui::SliderInt3(
                    "格子の分割数",
                    bakedGiResolution,
                    2,
                    32))
                {
                    bakedGi.resolutionX =
                        static_cast<std::uint32_t>(
                            std::max(
                                bakedGiResolution[0], 1));
                    bakedGi.resolutionY =
                        static_cast<std::uint32_t>(
                            std::max(
                                bakedGiResolution[1], 1));
                    bakedGi.resolutionZ =
                        static_cast<std::uint32_t>(
                            std::max(
                                bakedGiResolution[2], 1));
                    m_scene
                        .SetBakedGlobalIlluminationSettings(
                            bakedGi);
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "各軸のプローブの個数。多いほど間接光の変化が"
                        "細かくなりますが、ベイクに時間がかかります");
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "間接光の強さ",
                    &bakedGi.intensity,
                    0.0f,
                    4.0f,
                    "%.2f"))
                {
                    m_scene
                        .SetBakedGlobalIlluminationSettings(
                            bakedGi);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                // 間接光ベイクの進捗
                const float bakedGiProgress =
                    m_scene
                        .BakedGlobalIlluminationBakeProgress();
                if (bakedGiProgress >= 0.0f)
                {
                    ImGui::ProgressBar(
                        bakedGiProgress,
                        ImVec2(-1.0f, 0.0f));
                }
                else if (ImGui::Button("間接光をベイク"))
                {
                    m_scene
                        .RequestBakedGlobalIlluminationBake();
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "範囲内の各プローブで周囲を描いて焼き込みます。"
                        "シーンを変えたら押し直してください。結果は"
                        "シーンと一緒に保存されます");
                }
                if (!m_scene.HasBakedGlobalIllumination()
                    && bakedGi.enabled
                    && bakedGiProgress < 0.0f)
                {
                    ImGui::TextDisabled(
                        "まだベイクされていません。上のボタンを"
                        "押してください");
                }

                // 描画順は実際の後処理順に合わせ、光の筋をBloomより先に適用します。
                ImGui::SeparatorText(
                    "光の筋（ボリュメトリック）");
                // 編集中の光線設定
                auto volumetric = m_scene.VolumetricLight();
                if (ImGui::Checkbox(
                    "光の筋を有効化",
                    &volumetric.enabled))
                {
                    m_scene.SetVolumetricLightSettings(
                        volumetric);
                    RecordHistory();
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "空気中の塵に光が散る様子を描きます。窓から"
                        "差す光や木漏れ日がこれです。影を有効にした"
                        "平行光源（Directional Light）が必要です");
                }
                if (ImGui::SliderFloat(
                    "筋の濃さ",
                    &volumetric.intensity,
                    0.0f,
                    4.0f,
                    "%.2f"))
                {
                    m_scene.SetVolumetricLightSettings(
                        volumetric);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                // 光線のサンプル数
                int volumetricSamples =
                    static_cast<int>(
                        volumetric.sampleCount);
                if (ImGui::SliderInt(
                    "レイのサンプル数",
                    &volumetricSamples,
                    4,
                    128))
                {
                    volumetric.sampleCount =
                        static_cast<std::uint32_t>(
                            std::max(volumetricSamples, 1));
                    m_scene.SetVolumetricLightSettings(
                        volumetric);
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "多いほど滑らかになりますが重くなります。"
                        "少なすぎると縞模様が出ます");
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "届く距離",
                    &volumetric.maximumDistance,
                    1.0f,
                    500.0f,
                    "%.1f m"))
                {
                    m_scene.SetVolumetricLightSettings(
                        volumetric);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "前方散乱",
                    &volumetric.scattering,
                    0.0f,
                    0.95f,
                    "%.2f"))
                {
                    m_scene.SetVolumetricLightSettings(
                        volumetric);
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "上げるほど、光源の方を向いたときだけ強く"
                        "光ります。0にすると全方向へ均一に散ります");
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (volumetric.enabled
                    && !m_graphics.Settings().shadowsEnabled)
                {
                    ImGui::TextDisabled(
                        "グラフィック品質で影が無効です"
                        "（影が無いと光の筋は出ません）");
                }

                ImGui::SeparatorText("Bloom");
                // 編集中のBloom設定
                auto bloom = m_scene.Bloom();
                if (ImGui::Checkbox(
                    "ブルームを有効化",
                    &bloom.enabled))
                {
                    m_scene.SetBloomSettings(bloom);
                    RecordHistory();
                }
                if (ImGui::SliderFloat(
                    "発光しきい値##LensFlare",
                    &bloom.threshold,
                    0.0f,
                    4.0f,
                    "%.2f"))
                {
                    m_scene.SetBloomSettings(bloom);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "発光の強さ",
                    &bloom.intensity,
                    0.0f,
                    8.0f,
                    "%.2f"))
                {
                    m_scene.SetBloomSettings(bloom);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "発光の広がり",
                    &bloom.radius,
                    0.25f,
                    12.0f,
                    "%.2f"))
                {
                    m_scene.SetBloomSettings(bloom);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();

                ImGui::SeparatorText("画面アウトライン");
                // 編集中のアウトライン設定
                auto screenOutline = m_scene.ScreenOutline();
                if (ImGui::Checkbox(
                    "画面アウトラインを有効化",
                    &screenOutline.enabled))
                {
                    m_scene.SetScreenOutlineSettings(screenOutline);
                    RecordHistory();
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "シーンの深度からシルエットと形状の折れ目を検出して、"
                        "3Dだけへ線を重ねます。法線マップの細かな凹凸は"
                        "対象にしません");
                }
                if (ImGui::ColorEdit3(
                    "線の色##ScreenOutline",
                    &screenOutline.color.x,
                    ImGuiColorEditFlags_Float))
                {
                    m_scene.SetScreenOutlineSettings(screenOutline);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "線の強さ##ScreenOutline",
                    &screenOutline.intensity,
                    0.0f,
                    1.0f,
                    "%.2f"))
                {
                    m_scene.SetScreenOutlineSettings(screenOutline);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "線の太さ##ScreenOutline",
                    &screenOutline.thickness,
                    1.0f,
                    4.0f,
                    "%.1f px"))
                {
                    m_scene.SetScreenOutlineSettings(screenOutline);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "深度の感度##ScreenOutline",
                    &screenOutline.depthThreshold,
                    0.001f,
                    0.25f,
                    "%.3f"))
                {
                    m_scene.SetScreenOutlineSettings(screenOutline);
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "小さいほど奥行きの小さな段差も輪郭として拾います");
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "法線の感度##ScreenOutline",
                    &screenOutline.normalThreshold,
                    0.0f,
                    1.0f,
                    "%.2f"))
                {
                    m_scene.SetScreenOutlineSettings(screenOutline);
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "小さいほど緩やかな面の折れ目も輪郭として拾います");
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();

                ImGui::SeparatorText(
                    "Screen Space Lens Flare");
                // 編集中のレンズフレア設定
                auto lensFlare = m_scene.ScreenSpaceLensFlare();
                if (ImGui::Checkbox(
                    "レンズフレアを有効化",
                    &lensFlare.enabled))
                {
                    m_scene.SetScreenSpaceLensFlareSettings(
                        lensFlare);
                    RecordHistory();
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "高輝度部分からゴースト、ハロー、放射状の筋を"
                        "作ります。プロジェクト品質設定でも有効である"
                        "必要があります");
                }
                if (ImGui::SliderFloat(
                    "発光しきい値",
                    &lensFlare.threshold,
                    0.0f,
                    8.0f,
                    "%.2f"))
                {
                    m_scene.SetScreenSpaceLensFlareSettings(
                        lensFlare);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "フレアの強さ##LensFlare",
                    &lensFlare.intensity,
                    0.0f,
                    4.0f,
                    "%.2f"))
                {
                    m_scene.SetScreenSpaceLensFlareSettings(
                        lensFlare);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "ゴーストの分散##LensFlare",
                    &lensFlare.ghostDispersal,
                    0.01f,
                    1.0f,
                    "%.2f"))
                {
                    m_scene.SetScreenSpaceLensFlareSettings(
                        lensFlare);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "ハローの位置##LensFlare",
                    &lensFlare.haloWidth,
                    0.05f,
                    1.0f,
                    "%.2f"))
                {
                    m_scene.SetScreenSpaceLensFlareSettings(
                        lensFlare);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "色収差##LensFlare",
                    &lensFlare.chromaticAberration,
                    0.0f,
                    1.0f,
                    "%.2f"))
                {
                    m_scene.SetScreenSpaceLensFlareSettings(
                        lensFlare);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "放射状の筋##LensFlare",
                    &lensFlare.streakIntensity,
                    0.0f,
                    2.0f,
                    "%.2f"))
                {
                    m_scene.SetScreenSpaceLensFlareSettings(
                        lensFlare);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "筋の長さ##LensFlare",
                    &lensFlare.streakLength,
                    0.0f,
                    1.0f,
                    "%.2f"))
                {
                    m_scene.SetScreenSpaceLensFlareSettings(
                        lensFlare);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                // レンズフレアの光線数
                int streakDirections = static_cast<int>(
                    lensFlare.streakDirections);
                if (ImGui::SliderInt(
                    "筋の本数##LensFlare",
                    &streakDirections,
                    1,
                    4))
                {
                    lensFlare.streakDirections =
                        static_cast<std::uint32_t>(
                            streakDirections);
                    m_scene.SetScreenSpaceLensFlareSettings(
                        lensFlare);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "1で横一本（アナモルフィック風）、"
                        "2で十字、3以上で放射状。\n"
                        "本数ぶんパスが増えるので、上げると"
                        "少し重くなります。");
                }
                if (ImGui::SliderFloat(
                    "筋の角度##LensFlare",
                    &lensFlare.streakAngleDegrees,
                    0.0f,
                    180.0f,
                    "%.0f度"))
                {
                    m_scene.SetScreenSpaceLensFlareSettings(
                        lensFlare);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (lensFlare.enabled
                    && !m_graphics.Settings()
                        .screenSpaceLensFlareEnabled)
                {
                    ImGui::TextDisabled(
                        "グラフィック品質でScreen Space Lens Flareが"
                        "無効です");
                }

                ImGui::SeparatorText("被写界深度 (DoF)");
                // 編集中の被写界深度設定
                auto depthOfField = m_scene.DepthOfField();
                if (ImGui::Checkbox(
                    "被写界深度を有効化",
                    &depthOfField.enabled))
                {
                    m_scene.SetDepthOfFieldSettings(
                        depthOfField);
                    RecordHistory();
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "ピントの合う距離から離れたものをぼかします。"
                        "プロジェクト品質設定でも有効である必要が"
                        "あります");
                }
                if (ImGui::DragFloat(
                    "ピントの合う距離##DepthOfField",
                    &depthOfField.focusDistance,
                    0.1f,
                    0.01f,
                    10000.0f,
                    "%.2f m"))
                {
                    m_scene.SetDepthOfFieldSettings(
                        depthOfField);
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "カメラからこの距離にあるものが鋭く写ります。"
                        "見せたい被写体までの距離を入れてください");
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "ピントの合う幅##DepthOfField",
                    &depthOfField.focusRange,
                    0.0f,
                    50.0f,
                    "%.2f m"))
                {
                    m_scene.SetDepthOfFieldSettings(
                        depthOfField);
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "この幅の中はまったくぼけません。\n"
                        "0にすると焦点面ちょうどだけが鋭くなり、"
                        "手前も奥もすぐにぼけ始めます");
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "ぼけの強さ##DepthOfField",
                    &depthOfField.blurStrength,
                    0.0f,
                    4.0f,
                    "%.2f"))
                {
                    m_scene.SetDepthOfFieldSettings(
                        depthOfField);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "ぼけ半径の上限##DepthOfField",
                    &depthOfField.maximumRadius,
                    0.0f,
                    32.0f,
                    "%.1f px"))
                {
                    m_scene.SetDepthOfFieldSettings(
                        depthOfField);
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "ぼけの大きさと処理コストの上限です。\n"
                        "サンプル数は品質設定側なので、ここだけ広げると"
                        "ぼけの粒が目立ってきます");
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (depthOfField.enabled
                    && !m_graphics.Settings()
                        .depthOfFieldEnabled)
                {
                    ImGui::TextDisabled(
                        "グラフィック品質で被写界深度が無効です");
                }

                ImGui::SeparatorText(
                    "モーションブラー");
                // 編集中のモーションブラー設定
                auto motionBlur = m_scene.MotionBlur();
                if (ImGui::Checkbox(
                    "モーションブラーを有効化",
                    &motionBlur.enabled))
                {
                    m_scene.SetMotionBlurSettings(motionBlur);
                    RecordHistory();
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "カメラが動いたぶんだけ絵を伸ばします。\n"
                        "物体ごとの速度は持っていないので、止まって"
                        "いるカメラの前を走るキャラクターはブレません"
                        "（カメラを振る・走る・乗り物の演出に効きます）");
                }
                if (ImGui::SliderFloat(
                    "ブレの強さ##MotionBlur",
                    &motionBlur.intensity,
                    0.0f,
                    2.0f,
                    "%.2f"))
                {
                    m_scene.SetMotionBlurSettings(motionBlur);
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "1.0で「前フレームから今フレームまでに動いた"
                        "ぶん」をそのまま伸ばします\n"
                        "（シャッターが開いている割合に相当します）");
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "ブレの上限##MotionBlur",
                    &motionBlur.maximumRadius,
                    0.0f,
                    64.0f,
                    "%.0f px"))
                {
                    m_scene.SetMotionBlurSettings(motionBlur);
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "上限を切らないと、カメラを素早く振ったときに"
                        "画面全体が溶けます。\n"
                        "サンプル数は品質設定側なので、ここだけ広げると"
                        "ブレが縞に分かれて見えます");
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (motionBlur.enabled
                    && !m_graphics.Settings().motionBlurEnabled)
                {
                    ImGui::TextDisabled(
                        "グラフィック品質でモーションブラーが無効です");
                }

                ImGui::SeparatorText("自動露出");
                // 編集中の自動露出設定
                auto autoExposure = m_scene.AutoExposure();
                if (ImGui::Checkbox(
                    "自動露出を有効化",
                    &autoExposure.enabled))
                {
                    m_scene.SetAutoExposureSettings(
                        autoExposure);
                    RecordHistory();
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "画面の明るさを測って露出を上下させます。\n"
                        "暗い洞窟から外へ出たときに目が慣れていく、"
                        "あの表現です");
                }
                if (ImGui::SliderFloat(
                    "目標の明るさ##AutoExposure",
                    &autoExposure.keyValue,
                    0.01f,
                    1.0f,
                    "%.3f"))
                {
                    m_scene.SetAutoExposureSettings(
                        autoExposure);
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "画面全体をこの明るさへ寄せます。"
                        "写真の18%%グレー（0.18）が既定です");
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::DragFloat(
                    "明るさの下限##AutoExposure",
                    &autoExposure.minimumLuminance,
                    0.005f,
                    0.0001f,
                    100.0f,
                    "%.4f"))
                {
                    m_scene.SetAutoExposureSettings(
                        autoExposure);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::DragFloat(
                    "明るさの上限##AutoExposure",
                    &autoExposure.maximumLuminance,
                    0.05f,
                    0.0001f,
                    100.0f,
                    "%.3f"))
                {
                    m_scene.SetAutoExposureSettings(
                        autoExposure);
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "測った明るさをこの範囲へ丸めます。\n"
                        "真っ暗なシーンで開けきると暗部のノイズだけが"
                        "持ち上がり、真っ白なシーンで絞りきると何も"
                        "見えなくなるためです");
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "明るい方へ慣れる速さ##AutoExposure",
                    &autoExposure.speedToBright,
                    0.0f,
                    10.0f,
                    "%.2f /秒"))
                {
                    m_scene.SetAutoExposureSettings(
                        autoExposure);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "暗い方へ慣れる速さ##AutoExposure",
                    &autoExposure.speedToDark,
                    0.0f,
                    10.0f,
                    "%.2f /秒"))
                {
                    m_scene.SetAutoExposureSettings(
                        autoExposure);
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "本物の目も暗順応のほうが遅いので、既定を"
                        "分けています（明3.0 / 暗1.0）");
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (autoExposure.enabled)
                {
                    // 現在のビューポート描画先
                    const auto& target =
                        m_activeViewport == ViewportMode::Scene
                            ? m_sceneRenderTarget
                            : m_gameRenderTarget;
                    if (target.AdaptedLuminance() > 0.0f)
                    {
                        ImGui::TextDisabled(
                            "測定中の明るさ %.4f → 補正 %+.2f 段",
                            target.AdaptedLuminance(),
                            target.AutoExposureStops());
                    }
                    if (!m_graphics.Settings()
                        .autoExposureEnabled)
                    {
                        ImGui::TextDisabled(
                            "グラフィック品質で自動露出が無効です");
                    }
                    else if (!m_scene.ColorGrading()
                        .toneMappingEnabled)
                    {
                        ImGui::TextDisabled(
                            "トーンマッピングが無効なので効きません"
                            "（露出はトーンマップの中で掛かります）");
                    }
                }

                ImGui::SeparatorText("Color Grading");
                // 編集中の色調整設定
                auto colorGrading = m_scene.ColorGrading();
                if (ImGui::Checkbox(
                    "トーンマッピングを有効化",
                    &colorGrading.toneMappingEnabled))
                {
                    m_scene.SetColorGradingSettings(colorGrading);
                    RecordHistory();
                }
                if (ImGui::Checkbox(
                    "カラー調整を有効化",
                    &colorGrading.enabled))
                {
                    m_scene.SetColorGradingSettings(colorGrading);
                    RecordHistory();
                }
                if (ImGui::SliderFloat(
                    "露出",
                    &colorGrading.exposure,
                    -4.0f,
                    4.0f,
                    "%.2f"))
                {
                    m_scene.SetColorGradingSettings(colorGrading);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "コントラスト",
                    &colorGrading.contrast,
                    0.5f,
                    2.0f,
                    "%.2f"))
                {
                    m_scene.SetColorGradingSettings(colorGrading);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "彩度",
                    &colorGrading.saturation,
                    0.0f,
                    2.0f,
                    "%.2f"))
                {
                    m_scene.SetColorGradingSettings(colorGrading);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "色温度",
                    &colorGrading.temperature,
                    -1.0f,
                    1.0f,
                    "%.2f"))
                {
                    m_scene.SetColorGradingSettings(colorGrading);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "色かぶり",
                    &colorGrading.tint,
                    -1.0f,
                    1.0f,
                    "%.2f"))
                {
                    m_scene.SetColorGradingSettings(colorGrading);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                if (ImGui::SliderFloat(
                    "ビネット",
                    &colorGrading.vignette,
                    0.0f,
                    1.0f,
                    "%.2f"))
                {
                    m_scene.SetColorGradingSettings(colorGrading);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();
                ImGui::EndDisabled();

                // 物理演算の実行統計
                const auto& physics =
                    m_scene.PhysicsStats();
                // 2D・3D合計Collider数
                // Collider総数
                const std::size_t totalColliders =
                    physics.colliderCount2D
                    + physics.colliderCount3D;
                // 2D・3D合計の衝突候補数
                // Broad Phase候補ペア総数
                const std::size_t candidatePairs =
                    physics.candidatePairCount2D
                    + physics.candidatePairCount3D;
                // 2D・3D合計の狭域検査数
                // Narrow Phase検査総数
                const std::size_t narrowTests =
                    physics.narrowPhaseTestCount2D
                    + physics.narrowPhaseTestCount3D;
                ImGui::Text(
                    "Collider: %zu（2D %zu / 3D %zu）",
                    totalColliders,
                    physics.colliderCount2D,
                    physics.colliderCount3D);
                ImGui::Text(
                    "候補ペア: %zu / Narrow Phase: %zu",
                    candidatePairs,
                    narrowTests);
                ImGui::Text(
                    "使用セル: %zu / 接触中: %zu",
                    physics.occupiedCellCount2D
                        + physics.occupiedCellCount3D,
                    physics.activeContactCount);
                if (physics.oversizedColliderCount2D
                        + physics.oversizedColliderCount3D
                    != 0)
                {
                    ImGui::TextDisabled(
                        "巨大Collider %zu件は安全な全候補比較を使用",
                        physics.oversizedColliderCount2D
                            + physics.oversizedColliderCount3D);
                }
                if (!m_playing)
                {
                    ImGui::TextDisabled(
                        "統計は再生中に更新されます。");
                }
            }
            ImGui::End();
        }
    }

    void EditorLayer::DrawInspector(bool& open)
    {
        if (!open)
        {
            return;
        }

        ImGui::SetNextWindowSize(
            ImVec2{ InspectorWidth, 640.0f },
            ImGuiCond_FirstUseEver);

        // Inspectorウィンドウの表示設定
        constexpr ImGuiWindowFlags inspectorFlags =
            ImGuiWindowFlags_NoCollapse;

        if (m_addComponentPickerRequested)
        {
            ImGui::SetNextWindowFocus();
        }
        if (!ImGui::Begin(
            "インスペクター",
            &open,
            inspectorFlags))
        {
            ImGui::End();
            return;
        }
        // スクリーンショット撮影までInspector末尾を表示し続けます。
        if (m_screenshotScrollToBottom
            && !m_screenshotRequest.imagePath.empty())
        {
            ImGui::SetScrollY(ImGui::GetScrollMaxY());
        }

        if (IsMaterialAsset(m_selectedAsset))
        {
            DrawMaterialAssetInspector();
            ImGui::End();
            return;
        }
        if (IsDataAsset(m_selectedAsset))
        {
            DrawDataAssetInspector();
            ImGui::End();
            return;
        }
        if (IsFbxAsset(m_selectedAsset))
        {
            DrawModelAssetInspector();
            ImGui::End();
            return;
        }

        // 借用する選択中オブジェクト
        auto* selected = m_scene.FindGameObject(m_selectedObjectId);
        if (selected == nullptr)
        {
            ImGui::TextDisabled("ヒエラルキーからGameObjectを選択してください。");
            ImGui::End();
            return;
        }

        ImGui::BeginDisabled(m_playing);

        // 無効化中も項目説明を表示します(text: 説明文)。
        const auto showItemTooltip = [](const char* text)
        {
            if (ImGui::IsItemHovered(
                    ImGuiHoveredFlags_AllowWhenDisabled
                    | ImGuiHoveredFlags_DelayNormal))
            {
                ImGui::SetTooltip("%s", text);
            }
        };

        // GameObject名の入力バッファ
        std::array<char, 256> nameBuffer{};
        strncpy_s(
            nameBuffer.data(),
            nameBuffer.size(),
            selected->Name().c_str(),
            _TRUNCATE);
        // GameObjectの有効状態
        bool enabled = selected->IsEnabled();
        // シーン間の保持設定
        bool persistent = selected->IsPersistent();
        if (ImGui::BeginTable(
                "ObjectHeader",
                3,
                ImGuiTableFlags_NoSavedSettings
                    | ImGuiTableFlags_SizingStretchProp))
        {
            ImGui::TableSetupColumn(
                "Enabled",
                ImGuiTableColumnFlags_WidthFixed,
                ImGui::GetFrameHeight());
            ImGui::TableSetupColumn(
                "Name",
                ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn(
                "Persistent",
                ImGuiTableColumnFlags_WidthFixed,
                ImGui::GetFrameHeight());
            ImGui::TableNextRow();

            ImGui::TableSetColumnIndex(0);
            if (ImGui::Checkbox("##ObjectEnabled", &enabled))
            {
                selected->SetEnabled(enabled);
                RecordHistory();
            }
            showItemTooltip("有効 / 無効");

            ImGui::TableSetColumnIndex(1);
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::InputText(
                    "##ObjectName",
                    nameBuffer.data(),
                    nameBuffer.size()))
            {
                selected->SetName(nameBuffer.data());
            }
            showItemTooltip("名前");
            if (ImGui::IsItemDeactivatedAfterEdit())
            {
                RecordHistory();
            }

            ImGui::TableSetColumnIndex(2);
            ImGui::BeginDisabled(
                selected->Parent() != nullptr);
            if (ImGui::Checkbox(
                    "##PersistentAcrossScenes",
                    &persistent))
            {
                if (persistent)
                {
                    m_scene.DontDestroyOnLoad(
                        *selected);
                }
                else
                {
                    m_scene.DestroyOnLoad(
                        *selected);
                }
                RecordHistory();
            }
            ImGui::EndDisabled();
            showItemTooltip(
                selected->Parent() != nullptr
                    ? "シーン切替後も維持（ルートGameObjectで設定）"
                    : "シーン切替後も維持");

            ImGui::EndTable();
        }
        {
            // プロジェクト設定のタグ一覧から選択します。
            // タグが未登録として表示されるか
            const bool tagRegistered =
                selected->Tag().empty()
                || m_projectSettings.tags.empty()
                || std::ranges::find(
                        m_projectSettings.tags,
                        selected->Tag())
                    != m_projectSettings.tags.end();
            // 現在のタグ表示
            const std::string tagPreview =
                selected->Tag().empty()
                    ? std::string{ "Tag（未設定）" }
                    : (tagRegistered
                        ? selected->Tag()
                        : selected->Tag() + "（未登録）");
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::BeginCombo(
                    "##ObjectTag",
                    tagPreview.c_str()))
            {
                if (ImGui::Selectable(
                        "（未設定）",
                        selected->Tag().empty()))
                {
                    selected->SetTag({});
                    RecordHistory();
                }
                // 編集対象のタグ名
                for (const auto& tag :
                    m_projectSettings.tags)
                {
                    // 現在の候補タグか
                    const bool active =
                        selected->Tag() == tag;
                    if (ImGui::Selectable(
                            tag.c_str(),
                            active))
                    {
                        selected->SetTag(tag);
                        RecordHistory();
                    }
                    if (active)
                    {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::Separator();
                ImGui::SetNextItemWidth(160.0f);
                ImGui::InputTextWithHint(
                    "##NewTagName",
                    "新規タグ名",
                    m_newTagBuffer.data(),
                    m_newTagBuffer.size());
                ImGui::SameLine();
                if (ImGui::Button("追加")
                    && m_newTagBuffer[0] != '\0')
                {
                    if (AddProjectTag(
                            m_newTagBuffer.data()))
                    {
                        selected->SetTag(
                            m_newTagBuffer.data());
                        m_newTagBuffer.fill('\0');
                        RecordHistory();
                        ImGui::CloseCurrentPopup();
                    }
                }
                ImGui::EndCombo();
            }
            showItemTooltip(
                "Tag。FindGameObjectByTagで検索できます。"
                "候補はプロジェクト設定のタグ一覧です");
            if (!tagRegistered)
            {
                ImGui::TextColored(
                    ImVec4{ 1.0f, 0.75f, 0.3f, 1.0f },
                    "未登録のタグです");
                ImGui::SameLine();
                if (ImGui::SmallButton(
                        "タグ一覧へ登録"))
                {
                    static_cast<void>(
                        AddProjectTag(selected->Tag()));
                }
            }
        }
        // 描画カリングの設定はRenderCullingコンポーネントへ移りました（全オブジェクトに常時出ていた項目を、必要なオブジェクトにだけ付ける形にするため）。
        if (selected->IsPersistent())
        {
            // シーン間保持に使う識別キー。
            // シーン間保持に使う識別キー。
            std::array<char, 256>
                persistenceKey{};
            strncpy_s(
                persistenceKey.data(),
                persistenceKey.size(),
                selected->PersistenceKey().c_str(),
                _TRUNCATE);
            if (ImGui::InputText(
                "永続キー",
                persistenceKey.data(),
                persistenceKey.size()))
            {
                try
                {
                    m_scene.DontDestroyOnLoad(
                        *selected,
                        persistenceKey.data());
                }
                // 失敗原因の詳細
                catch (const std::exception&
                    exception)
                {
                    SetStatus(exception.what());
                }
            }
            if (ImGui::IsItemDeactivatedAfterEdit())
            {
                RecordHistory();
            }
        }

        // Prefab変更の復帰が発生したか
        bool prefabReverted = false;
        // 借用するPrefabルート
        if (auto* prefabRoot =
                m_scene.FindPrefabInstanceRoot(*selected);
            prefabRoot != nullptr)
        {
            ImGui::SeparatorText("Prefab");
            ImGui::TextWrapped(
                "元Prefab: %s",
                PathToUtf8(
                    prefabRoot->PrefabAssetPath()).c_str());
            // 元アセットへすぐ辿れるようにします。
            if (ImGui::SmallButton(
                "元Prefabを選択##PrefabLocate"))
            {
                // 元Prefabアセットのパス
                const auto prefabAsset =
                    prefabRoot->PrefabAssetPath();
                m_selectedAsset = prefabAsset;
                m_assetDirectory =
                    prefabAsset.parent_path();
                static_cast<void>(
                    m_editorExtensions.SetPanelOpen(
                        AssetBrowserPanelId,
                        true));
                RefreshAssets();
                SetStatus(
                    "Prefabアセットを選択しました: "
                    + PathToUtf8(prefabAsset.filename()));
            }
            ImGui::SameLine();
            if (ImGui::SmallButton(
                "インスタンスルートを選択##PrefabRoot"))
            {
                SelectObject(prefabRoot->Id(), false);
            }
            if (prefabRoot != selected)
            {
                ImGui::Text(
                    "インスタンスルート: %s",
                    prefabRoot->Name().c_str());
            }

            // Prefab状態の確認時刻
            const double now = ImGui::GetTime();
            if (m_prefabStatusRootId
                    != prefabRoot->Id()
                || now >= m_nextPrefabStatusRefresh)
            {
                m_prefabStatusRootId =
                    prefabRoot->Id();
                m_nextPrefabStatusRefresh =
                    now + 0.5;
                m_prefabStatusError.clear();
                m_prefabOverrides.clear();
                try
                {
                    // Prefab差分の一覧
                    const auto overrides =
                        m_scene.GetPrefabOverrides(
                            *prefabRoot);
                    m_prefabOverrides.reserve(
                        overrides.size());
                    // 処理対象の値
                    for (const auto& value :
                        overrides)
                    {
                        m_prefabOverrides.push_back(
                            PrefabOverrideDisplay{
                                value.path,
                                FormatPrefabOverridePath(
                                    value.path),
                                TruncatePrefabValue(
                                    value.sourceValue),
                                TruncatePrefabValue(
                                    value.instanceValue),
                                value.canApplyIndividually
                            });
                    }
                    m_prefabHasOverrides =
                        !m_prefabOverrides.empty();
                }
                // 失敗原因の詳細
                catch (const std::exception& exception)
                {
                    m_prefabHasOverrides = false;
                    m_prefabStatusError =
                        exception.what();
                }
            }

            if (!m_prefabStatusError.empty())
            {
                ImGui::TextWrapped(
                    "状態: 読み込みエラー - %s",
                    m_prefabStatusError.c_str());
            }
            else if (m_prefabHasOverrides)
            {
                ImGui::TextColored(
                    ImVec4{ 1.0f, 0.72f, 0.2f, 1.0f },
                    "状態: Overrideあり");
            }
            else
            {
                ImGui::TextDisabled(
                    "状態: 元Prefabと同じ");
            }

            ImGui::BeginDisabled(
                !m_prefabStatusError.empty()
                || !m_prefabHasOverrides);
            if (ImGui::Button("Apply"))
            {
                ApplySelectedPrefab();
            }
            ImGui::SameLine();
            if (ImGui::Button("Revert"))
            {
                prefabReverted =
                    RevertSelectedPrefab();
            }
            ImGui::EndDisabled();
            ImGui::TextDisabled(
                "Apply: 元Prefabへ反映 / Revert: 変更を破棄");

            // Prefab差分件数の見出し
            const std::string overrideHeader =
                "Override詳細 ("
                + std::to_string(
                    m_prefabOverrides.size())
                + ")";
            if (!m_prefabOverrides.empty()
                && ImGui::TreeNode(
                    overrideHeader.c_str()))
            {
                // 現在処理する項目の添字
                for (std::size_t index = 0;
                    index < m_prefabOverrides.size();
                    ++index)
                {
                    // 適用後に一覧走査を終了するか
                    bool stopOverrideLoop = false;
                    // 現在表示するPrefab差分
                    const auto& entry =
                        m_prefabOverrides[index];
                    ImGui::PushID(
                        static_cast<int>(index));
                    ImGui::TextWrapped(
                        "%s",
                        entry.label.c_str());
                    ImGui::TextDisabled(
                        "元: %s",
                        entry.sourceValue.c_str());
                    ImGui::TextWrapped(
                        "現在: %s",
                        entry.instanceValue.c_str());

                    if (entry.canApplyIndividually)
                    {
                        if (ImGui::SmallButton(
                            "この項目をApply"))
                        {
                            ApplySelectedPrefabOverride(
                                entry.path);
                            stopOverrideLoop = true;
                        }
                        ImGui::SameLine();
                        if (ImGui::SmallButton(
                            "この項目をRevert"))
                        {
                            prefabReverted =
                                RevertSelectedPrefabOverride(
                                    entry.path);
                            stopOverrideLoop = true;
                        }
                    }
                    else
                    {
                        ImGui::TextDisabled(
                            "構造差分は階層全体のApply／Revertを使用");
                    }
                    ImGui::Separator();
                    ImGui::PopID();
                    if (stopOverrideLoop)
                    {
                        break;
                    }
                }
                ImGui::TreePop();
            }
        }

        if (prefabReverted)
        {
            ImGui::EndDisabled();
            ImGui::End();
            return;
        }

        // 選択オブジェクトのTransform参照
        auto& transform = selected->GetTransform();
        if (ImGui::CollapsingHeader(
                "Transform",
                ImGuiTreeNodeFlags_DefaultOpen))
        {
            ImGui::TextDisabled("数値を左右ドラッグ / Ctrl+クリックで直接入力");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Altで細かく、Shiftで大きく調整できます。");
            // Inspectorの座標表示桁数
            const auto decimalsFormat = InspectorFloatFormat();
            const bool hasUIRect = selected->GetComponent<UIRectTransformComponent>() != nullptr;
            if (hasUIRect)
            {
                ImGui::TextWrapped("UIの位置はUI Rect Transformで編集します。ゲームビューの「UI編集」で移動・リサイズできます。");
            }
            ImGui::BeginDisabled(hasUIRect);
            ImGui::DragFloat3(
                "位置",
                &transform.position.x,
                0.05f,
                0.0f,
                0.0f,
                decimalsFormat.c_str());
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip(
                    "左からX / Y / Z（ローカル座標）\n"
                    "ドラッグで移動、Ctrl+クリックで数値入力\n"
                    "Altで細かく、Shiftで大きく調整できます。");
            }
            if (ImGui::IsItemDeactivatedAfterEdit())
            {
                RecordHistory();
            }
            ImGui::EndDisabled();

            // 回転の正本はクォータニオンなので、表示するオイラー角はそこから変換して作ります。
            // ただし同じ回転を表すオイラー角は複数あるため、変換した値をそのまま入力欄へ入れると編集中に数値が飛びます（90度付近で別の等価な組み合わせへ切り替わる）。
            // 正本Quaternionから求めた表示角
            const auto currentEuler =
                transform.EulerAngles();
            // 編集中の度単位の回転値
            DirectX::XMFLOAT3 rotationDegrees{
                DirectX::XMConvertToDegrees(
                    currentEuler.x),
                DirectX::XMConvertToDegrees(
                    currentEuler.y),
                DirectX::XMConvertToDegrees(
                    currentEuler.z)
            };
            if (m_rotationEditObjectId
                    == selected->Id()
                && m_rotationEditActive)
            {
                rotationDegrees = m_rotationEditDegrees;
            }
            if (ImGui::DragFloat3(
                "回転",
                &rotationDegrees.x,
                0.5f, 0.0f, 0.0f,
                decimalsFormat.c_str()))
            {
                m_rotationEditObjectId = selected->Id();
                m_rotationEditActive = true;
                m_rotationEditDegrees = rotationDegrees;
                transform.SetEulerAngles({
                    DirectX::XMConvertToRadians(
                        rotationDegrees.x),
                    DirectX::XMConvertToRadians(
                        rotationDegrees.y),
                    DirectX::XMConvertToRadians(
                        rotationDegrees.z)
                });
            }
            if (ImGui::IsItemDeactivatedAfterEdit())
            {
                RecordHistory();
            }
            if (!ImGui::IsItemActive()
                && m_rotationEditObjectId
                    == selected->Id())
            {
                // 編集から離れたら、次はクォータニオンから作った値を見せます（他の操作で回された結果を反映）。
                m_rotationEditActive = false;
            }

            ImGui::DragFloat3(
                "拡縮",
                &transform.scale.x,
                0.01f, 0.0f, 0.0f,
                decimalsFormat.c_str());
            if (ImGui::IsItemDeactivatedAfterEdit())
            {
                RecordHistory();
            }
        }

        // 走査後に削除するComponent
        Component* componentToRemove{};
        // 表示中の走査を崩さないよう、コンポーネントの並べ替えは走査後に適用します。
        struct PendingComponentReorder final
        {
            // 移動する借用コンポーネント
            const Component* moved{};
            // ParallaxまたはJointの参照GameObject
            const Component* reference{};
            // 対象コンポーネントの後へ挿入するか
            bool insertAfter{};
            // 並べ替え要求の有無
            bool requested{};
        };
        // 走査後に処理する並べ替え要求
        PendingComponentReorder pendingComponentReorder{};

        // PBR欄を描画します(renderer: 対象, target: 各処理の対象, path: 設定パス)。
        const auto drawPbrMapSlots =
            [this](auto* renderer)
            {
                if (!ImGui::TreeNode("PBRマップ（粗さ・金属度・遮蔽・発光）"))
                {
                    return;
                }
                ImGui::TextDisabled(
                    "粗さ・金属度マップは上の数値へ掛け算されます。"
                    "遮蔽は環境光にだけ掛かり、発光はライティングと"
                    "無関係に足されます（Bloomが滲ませます）。");

                struct Slot final
                {
                    // 入力欄またはUI要素の表示名
                    const char* label;
                    // 対象Rendererのマップパスを読む処理
                    std::filesystem::path (*get)(
                        decltype(renderer));
                    // 対象Rendererのマップパスを設定する処理
                    void (*set)(
                        decltype(renderer),
                        std::filesystem::path);
                };
                // 4種のPBRマップに共通の読込・設定処理をまとめます。
                const Slot slots[]{
                    {
                        "粗さマップ",
                        [](decltype(renderer) target)
                        {
                            return target->RoughnessTexturePath();
                        },
                        [](decltype(renderer) target,
                            std::filesystem::path path)
                        {
                            target->SetRoughnessTexturePath(
                                std::move(path));
                        }
                    },
                    {
                        "金属度マップ",
                        [](decltype(renderer) target)
                        {
                            return target->MetallicTexturePath();
                        },
                        [](decltype(renderer) target,
                            std::filesystem::path path)
                        {
                            target->SetMetallicTexturePath(
                                std::move(path));
                        }
                    },
                    {
                        "遮蔽（AO）マップ",
                        [](decltype(renderer) target)
                        {
                            return target->OcclusionTexturePath();
                        },
                        [](decltype(renderer) target,
                            std::filesystem::path path)
                        {
                            target->SetOcclusionTexturePath(
                                std::move(path));
                        }
                    },
                    {
                        "発光マップ",
                        [](decltype(renderer) target)
                        {
                            return target->EmissiveTexturePath();
                        },
                        [](decltype(renderer) target,
                            std::filesystem::path path)
                        {
                            target->SetEmissiveTexturePath(
                                std::move(path));
                        }
                    }
                };

                // PBRマップ欄
                for (const auto& slot : slots)
                {
                    ImGui::PushID(slot.label);
                    // 現在割り当て中のPBRマップ
                    const auto current = slot.get(renderer);
                    // 現在のマップパス表示
                    const auto currentText = PathToUtf8(current);
                    ImGui::TextWrapped(
                        "%s: %s",
                        slot.label,
                        currentText.empty()
                            ? "（未設定）"
                            : currentText.c_str());
                    if (ImGui::BeginDragDropTarget())
                    {
                        // ドロップしたアセット情報
                        if (const ImGuiPayload* payload =
                            ImGui::AcceptDragDropPayload(
                                AssetPayload))
                        {
                            // ドロップしたAnimationまたはControllerのパス
                            const auto droppedPath =
                                PathFromUtf8(
                                    static_cast<const char*>(
                                        payload->Data));
                            if (!IsTextureAsset(droppedPath))
                            {
                                SetStatus(
                                    "画像ファイルをドロップしてください",
                                    true);
                            }
                            else
                            {
                                try
                                {
                                    slot.set(
                                        renderer,
                                        droppedPath);
                                    RecordHistory();
                                    SetStatus(
                                        "マップを割り当てました");
                                }
                                // 失敗原因の詳細
                                catch (
                                    const std::exception&
                                        exception)
                                {
                                    SetStatus(
                                        exception.what(),
                                        true);
                                }
                            }
                        }
                        ImGui::EndDragDropTarget();
                    }
                    ImGui::BeginDisabled(
                        !IsTextureAsset(m_selectedAsset));
                    if (ImGui::Button("選択画像を割り当て"))
                    {
                        try
                        {
                            slot.set(renderer, m_selectedAsset);
                            RecordHistory();
                            SetStatus(
                                "マップを割り当てました");
                        }
                        // 失敗原因の詳細
                        catch (const std::exception& exception)
                        {
                            SetStatus(exception.what(), true);
                        }
                    }
                    ImGui::EndDisabled();
                    if (!current.empty())
                    {
                        ImGui::SameLine();
                        if (ImGui::Button("解除"))
                        {
                            slot.set(renderer, {});
                            RecordHistory();
                        }
                    }
                    ImGui::PopID();
                }

                // 環境遮蔽の強さ
                float occlusionStrength =
                    renderer->OcclusionStrength();
                if (ImGui::SliderFloat(
                    "遮蔽の強さ",
                    &occlusionStrength,
                    0.0f,
                    1.0f))
                {
                    renderer->SetOcclusionStrength(
                        occlusionStrength);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // PBR発光色
                auto emissive = renderer->EmissiveColor();
                if (ImGui::ColorEdit3(
                    "発光色",
                    &emissive.x,
                    ImGuiColorEditFlags_HDR
                        | ImGuiColorEditFlags_Float))
                {
                    renderer->SetEmissiveColor(emissive);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                ImGui::TextDisabled(
                    "発光色を1より大きくするとBloomが強く出ます。");
                ImGui::TreePop();
            };

        // 再生成や並べ替え後も折りたたみ状態を保つ、型別の順序を記録します。
        std::unordered_map<std::string_view, int>
            componentTypeOrdinals;

        // 編集対象のコンポーネント
        for (auto& component : selected->Components())
        {
            // コンポーネントの型名
            const auto componentTypeName =
                component->TypeName();
            // 折りたたみ状態を保つUI識別子
            const std::string componentIdKey =
                std::string(componentTypeName)
                + '#'
                + std::to_string(
                    componentTypeOrdinals[
                        componentTypeName]++);
            ImGui::PushID(componentIdKey.c_str());
            // コンポーネントの表示名
            std::string componentLabel;
            // 現在編集するNative Script
            if (const auto* nativeScript =
                    dynamic_cast<
                        const NativeScriptComponent*>(
                            component.get()))
            {
                componentLabel =
                    nativeScript->DisplayName()
                    + " [C++]";
            }
            else
            {
                componentLabel =
                    ComponentDisplayName(
                        component->TypeName());
            }
            // コンポーネントの有効状態
            bool componentEnabled = component->IsEnabled();
            // コンポーネント欄の展開状態
            bool componentOpen = false;
            ImGui::Separator();
            if (ImGui::BeginTable(
                    "ComponentHeader",
                    3,
                    ImGuiTableFlags_NoSavedSettings
                        | ImGuiTableFlags_SizingStretchProp))
            {
                ImGui::TableSetupColumn(
                    "Enabled",
                    ImGuiTableColumnFlags_WidthFixed,
                    ImGui::GetFrameHeight());
                ImGui::TableSetupColumn(
                    "Name",
                    ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn(
                    "Remove",
                    ImGuiTableColumnFlags_WidthFixed,
                    ImGui::GetFrameHeight());
                ImGui::TableNextRow();

                ImGui::TableSetColumnIndex(0);
                if (ImGui::Checkbox(
                        "##ComponentEnabled",
                        &componentEnabled))
                {
                    component->SetEnabled(componentEnabled);
                    RecordHistory();
                }
                showItemTooltip("有効 / 無効");

                ImGui::TableSetColumnIndex(2);
                if (ImGui::SmallButton("×"))
                {
                    componentToRemove = component.get();
                }
                showItemTooltip("コンポーネントを削除");

                ImGui::TableSetColumnIndex(1);
                componentOpen = ImGui::CollapsingHeader(
                    componentLabel.c_str(),
                    ImGuiTreeNodeFlags_DefaultOpen
                        | ImGuiTreeNodeFlags_FramePadding
                        | ImGuiTreeNodeFlags_SpanAvailWidth);

                // ヘッダーをつかんで並び替えられるようにします。
                // ドラッグ中に折りたたみが切り替わらないよう、ソースにしたときはヘッダー名だけを見せます。
                if (!m_playing
                    && ImGui::BeginDragDropSource())
                {
                    // 並べ替え対象の借用ポインター
                    const Component* pointer =
                        component.get();
                    ImGui::SetDragDropPayload(
                        ComponentPayload,
                        &pointer,
                        sizeof(pointer));
                    ImGui::TextUnformatted(
                        componentLabel.c_str());
                    ImGui::EndDragDropSource();
                }
                if (!m_playing
                    && ImGui::BeginDragDropTarget())
                {
                    // コンポーネント欄の左上位置
                    const ImVec2 headerMinimum =
                        ImGui::GetItemRectMin();
                    // コンポーネント欄の右下位置
                    const ImVec2 headerMaximum =
                        ImGui::GetItemRectMax();
                    // 挿入位置判定に使う高さ
                    const float headerHeight = std::max(
                        headerMaximum.y - headerMinimum.y,
                        1.0f);
                    // 対象コンポーネントの後へ挿入するか
                    const bool insertAfter =
                        (ImGui::GetMousePos().y
                            - headerMinimum.y)
                            / headerHeight
                        > 0.5f;
                    // ドロップしたアセット情報
                    if (const ImGuiPayload* payload =
                            ImGui::AcceptDragDropPayload(
                                ComponentPayload,
                                ImGuiDragDropFlags_AcceptBeforeDelivery
                                    | ImGuiDragDropFlags_AcceptNoDrawDefaultRect))
                    {
                        // ドラッグ挿入位置を描くリスト
                        auto* const drawList =
                            ImGui::GetWindowDrawList();
                        // ドラッグ挿入位置の強調色
                        const auto highlight =
                            ImGui::GetColorU32(
                                ImGuiCol_DragDropTarget);
                        // 挿入位置のY座標
                        const float lineY = insertAfter
                            ? headerMaximum.y
                            : headerMinimum.y;
                        drawList->AddLine(
                            ImVec2{ headerMinimum.x, lineY },
                            ImVec2{ headerMaximum.x, lineY },
                            highlight,
                            3.0f);
                        drawList->AddCircleFilled(
                            ImVec2{
                                headerMinimum.x + 3.0f,
                                lineY },
                            4.0f,
                            highlight);
                        if (payload->IsDelivery())
                        {
                            // ドラッグ元の借用コンポーネント
                            const Component* dragged{};
                            std::memcpy(
                                &dragged,
                                payload->Data,
                                sizeof(dragged));
                            pendingComponentReorder = {
                                dragged,
                                component.get(),
                                insertAfter,
                                true
                            };
                        }
                    }
                    ImGui::EndDragDropTarget();
                }

                ImGui::EndTable();
            }

            if (!componentOpen)
            {
                ImGui::PopID();
                continue;
            }

            // 現在編集するカメラ
            if (auto* camera = dynamic_cast<CameraComponent*>(component.get()))
            {
                // カメラの縦方向の視野角
                float fieldOfView = DirectX::XMConvertToDegrees(
                    camera->VerticalFieldOfView());
                if (ImGui::SliderFloat(
                    "視野角",
                    &fieldOfView,
                    20.0f,
                    120.0f,
                    "%.1f deg"))
                {
                    camera->SetVerticalFieldOfView(
                        DirectX::XMConvertToRadians(fieldOfView));
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                ImGui::Text(
                    "近距離/遠距離: %.3f / %.1f",
                    camera->NearPlane(),
                    camera->FarPlane());

                if (m_scene.MainCamera() != camera)
                {
                    if (ImGui::Button("メインカメラに設定"))
                    {
                        m_scene.SetMainCamera(*camera);
                        RecordHistory();
                    }
                }
                else
                {
                    ImGui::TextDisabled("メインカメラ");
                }

                ImGui::SeparatorText("描画先（Render Texture）");
                // カメラの描画先名バッファ
                std::array<char, 64> targetName{};
                strncpy_s(
                    targetName.data(),
                    targetName.size(),
                    camera->TargetTexture().c_str(),
                    _TRUNCATE);
                if (ImGui::InputText(
                    "テクスチャ名##CameraTarget",
                    targetName.data(),
                    targetName.size()))
                {
                    camera->SetTargetTexture(
                        targetName.data());
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                showItemTooltip(
                    "名前を入れると画面ではなくテクスチャへ描画します。"
                    "同じ名前をSprite RendererやUI Imageの"
                    "「Render Texture」に指定すると画面に出せます"
                    "（ミニマップ・防犯カメラ）。空にすると通常の"
                    "カメラに戻ります");
                if (camera->RendersToTexture())
                {
                    // Colliderまたは描画サイズ
                    int size[2]{
                        static_cast<int>(
                            camera->TargetTextureWidth()),
                        static_cast<int>(
                            camera->TargetTextureHeight())
                    };
                    if (ImGui::DragInt2(
                        "解像度##CameraTarget",
                        size,
                        1.0f,
                        16,
                        4096))
                    {
                        camera->SetTargetTextureSize(
                            static_cast<std::uint32_t>(
                                std::clamp(size[0], 16, 4096)),
                            static_cast<std::uint32_t>(
                                std::clamp(size[1], 16, 4096)));
                    }
                    if (ImGui::IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }
                    // 描画先のクリア色
                    auto clearColor =
                        camera->TargetClearColor();
                    if (ImGui::ColorEdit4(
                        "背景色##CameraTarget",
                        &clearColor.x))
                    {
                        camera->SetTargetClearColor(
                            clearColor);
                    }
                    if (ImGui::IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }
                    ImGui::TextDisabled(
                        "2D/UIはテクスチャへ描かれません");
                }
            }
            // 現在編集する平行光源
            else if (auto* directionalLight =
                dynamic_cast<DirectionalLightComponent*>(
                    component.get()))
            {
                // 編集中の色
                auto color = directionalLight->Color();
                if (ImGui::ColorEdit3("ライト色", &color.x))
                {
                    directionalLight->SetColor(color);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 編集中の光源や効果の強度
                float intensity = directionalLight->Intensity();
                if (ImGui::SliderFloat(
                    "強度",
                    &intensity,
                    0.0f,
                    16.0f,
                    "%.2f"))
                {
                    directionalLight->SetIntensity(intensity);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 太陽などの見かけの角度
                float angularDiameter =
                    directionalLight->
                        AngularDiameterDegrees();
                if (ImGui::SliderFloat(
                    "見かけの大きさ（度）",
                    &angularDiameter,
                    0.0f,
                    20.0f,
                    "%.2f"))
                {
                    directionalLight->
                        SetAngularDiameterDegrees(
                            angularDiameter);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "空に見えている光源の直径です。"
                        "本物の太陽は0.53度。\n"
                        "つるつるした物のハイライトの大きさが"
                        "これで決まります。\n"
                        "0にすると点になり、"
                        "ハイライトが消えたように見えます。");
                }

                // 平行光源の影設定
                bool castsShadows =
                    directionalLight->CastsShadows();
                if (ImGui::Checkbox(
                    "影を落とす",
                    &castsShadows))
                {
                    directionalLight->SetCastsShadows(
                        castsShadows);
                    RecordHistory();
                }

                if (directionalLight->CastsShadows())
                {
                    // 影の描画距離
                    float shadowDistance =
                        directionalLight->ShadowDistance();
                    if (ImGui::DragFloat(
                        "影の描画距離",
                        &shadowDistance,
                        0.5f,
                        2.0f,
                        1000.0f,
                        "%.1f"))
                    {
                        directionalLight->SetShadowDistance(
                            shadowDistance);
                    }
                    if (ImGui::IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }

                    // 影カスケードの分割数
                    int cascadeCount = static_cast<int>(
                        directionalLight->
                            ShadowCascadeCount());
                    if (ImGui::SliderInt(
                        "カスケード数",
                        &cascadeCount,
                        1,
                        4))
                    {
                        directionalLight->
                            SetShadowCascadeCount(
                                static_cast<std::uint32_t>(
                                    cascadeCount));
                    }
                    if (ImGui::IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }

                    // 影カスケードの分割バランス
                    float splitLambda =
                        directionalLight->
                            ShadowSplitLambda();
                    if (ImGui::SliderFloat(
                        "分割バランス",
                        &splitLambda,
                        0.0f,
                        1.0f,
                        "%.2f"))
                    {
                        directionalLight->
                            SetShadowSplitLambda(
                                splitLambda);
                    }
                    if (ImGui::IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }
                    if (ImGui::IsItemHovered())
                    {
                        ImGui::SetTooltip(
                            "0: 均等分割 / 1: 近景を高精細化");
                    }

                    // 影距離に対する分割境界の比率
                    auto cascadeSplits =
                        directionalLight->
                            ShadowCascadeSplits();
                    if (ImGui::DragFloat3(
                        "分割境界の比率",
                        cascadeSplits.data(),
                        0.005f,
                        0.0f,
                        1.0f,
                        "%.4f"))
                    {
                        directionalLight->
                            SetShadowCascadeSplits(
                                cascadeSplits);
                    }
                    if (ImGui::IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }
                    if (ImGui::IsItemHovered())
                    {
                        ImGui::SetTooltip(
                            "影距離に対する1〜3番目の境界の位置です。\n"
                            "使う分の値が0より大きく1未満で、順に増えているときは"
                            "分割バランスの代わりに使います。\n"
                            "すべて0なら分割バランスで決めます。\n"
                            "Unityの既定の4分割は 0.0667 / 0.2 / 0.4667 です。");
                    }

                    // 影の不透明度
                    float shadowStrength =
                        directionalLight->ShadowStrength();
                    if (ImGui::SliderFloat(
                        "影の濃さ",
                        &shadowStrength,
                        0.0f,
                        1.0f,
                        "%.2f"))
                    {
                        directionalLight->SetShadowStrength(
                            shadowStrength);
                    }
                    if (ImGui::IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }

                    // 影の深度バイアス
                    float shadowBias =
                        directionalLight->ShadowBias();
                    if (ImGui::DragFloat(
                        "影バイアス",
                        &shadowBias,
                        0.0001f,
                        0.0f,
                        0.02f,
                        "%.5f"))
                    {
                        directionalLight->SetShadowBias(
                            shadowBias);
                    }
                    if (ImGui::IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }

                    // 影の法線バイアス
                    float normalBias =
                        directionalLight->ShadowNormalBias();
                    if (ImGui::DragFloat(
                        "法線バイアス",
                        &normalBias,
                        0.0001f,
                        0.0f,
                        0.1f,
                        "%.5f"))
                    {
                        directionalLight->
                            SetShadowNormalBias(normalBias);
                    }
                    if (ImGui::IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }

                    ImGui::TextDisabled(
                        "最初の有効な影対応ライトを"
                        "2048px x 最大4分割で描画します。");
                    ImGui::TextDisabled(
                        "影範囲はテクセル単位に固定され、"
                        "カメラ移動時の揺れを抑えます。");
                }

                // ワールド空間での光源方向
                const auto direction =
                    directionalLight->WorldDirection();
                ImGui::Text(
                    "ワールド方向: %.2f, %.2f, %.2f",
                    direction.x,
                    direction.y,
                    direction.z);
                ImGui::TextDisabled(
                    "Transformの回転で方向を変更します。"
                    "有効な先頭3灯まで描画されます。");
            }
            // 現在編集する点光源
            else if (auto* pointLight =
                dynamic_cast<PointLightComponent*>(
                    component.get()))
            {
                // 編集中の色
                auto color = pointLight->Color();
                if (ImGui::ColorEdit3("ライト色", &color.x))
                {
                    pointLight->SetColor(color);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 編集中の光源や効果の強度
                float intensity = pointLight->Intensity();
                if (ImGui::SliderFloat(
                    "強度",
                    &intensity,
                    0.0f,
                    64.0f,
                    "%.2f"))
                {
                    pointLight->SetIntensity(intensity);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // Point Lightの範囲
                float range = pointLight->Range();
                if (ImGui::DragFloat(
                    "範囲",
                    &range,
                    0.1f,
                    0.1f,
                    1000.0f,
                    "%.1f"))
                {
                    pointLight->SetRange(range);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 点光源の影設定
                bool pointCastsShadows =
                    pointLight->CastsShadows();
                if (ImGui::Checkbox(
                        "影を落とす##PointLight",
                        &pointCastsShadows))
                {
                    pointLight->SetCastsShadows(
                        pointCastsShadows);
                    RecordHistory();
                }
                if (pointCastsShadows)
                {
                    // 点光源の影の濃さ
                    float pointShadowStrength =
                        pointLight->ShadowStrength();
                    if (ImGui::SliderFloat(
                        "影の濃さ##PointLight",
                        &pointShadowStrength,
                        0.0f,
                        1.0f,
                        "%.2f"))
                    {
                        pointLight->SetShadowStrength(
                            pointShadowStrength);
                    }
                    if (ImGui::
                        IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }
                    // 点光源の影バイアス
                    float pointShadowBias =
                        pointLight->ShadowBias();
                    if (ImGui::SliderFloat(
                        "影バイアス##PointLight",
                        &pointShadowBias,
                        0.0f,
                        0.02f,
                        "%.4f"))
                    {
                        pointLight->SetShadowBias(
                            pointShadowBias);
                    }
                    if (ImGui::
                        IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }
                    ImGui::TextDisabled(
                        "影を落とせるポイントライトは"
                        "同時に1灯です");
                }
                ImGui::TextDisabled(
                    "距離に応じて二次減衰します。"
                    "有効な先頭16灯まで描画されます。");
            }
            // 現在編集する2D光源
            else if (auto* light2D =
                dynamic_cast<Light2DComponent*>(
                    component.get()))
            {
                // 2D光源の色
                auto light2DColor = light2D->Color();
                if (ImGui::ColorEdit3(
                        "ライト色##Light2D",
                        &light2DColor.x))
                {
                    light2D->SetColor(light2DColor);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 2D光源の強度
                float light2DIntensity =
                    light2D->Intensity();
                if (ImGui::SliderFloat(
                    "強度##Light2D",
                    &light2DIntensity,
                    0.0f,
                    16.0f,
                    "%.2f"))
                {
                    light2D->SetIntensity(
                        light2DIntensity);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 2D光源の半径
                float light2DRadius = light2D->Radius();
                if (ImGui::DragFloat(
                    "半径##Light2D",
                    &light2DRadius,
                    1.0f,
                    1.0f,
                    100000.0f,
                    "%.0f"))
                {
                    light2D->SetRadius(light2DRadius);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 2D光源がUIにも作用するか
                bool light2DAffectsUI = light2D->AffectsUI();
                if (ImGui::Checkbox(
                    "UIも照らす##Light2D",
                    &light2DAffectsUI))
                {
                    light2D->SetAffectsUI(light2DAffectsUI);
                    RecordHistory();
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "既定は切です。"
                        "UIは読めることが最優先なので、"
                        "普通は照らしません。\n"
                        "ランタンでメニューを照らすような"
                        "演出のときだけ入れてください。");
                }

                ImGui::TextDisabled(
                    "Sprite RendererとTilemapを加算式に"
                    "照らします（Particleや独自Shader付き"
                    "Spriteは対象外。暗くはならず、近いほど"
                    "明るく色づきます。画面で16灯まで）。");
            }
            // 現在編集するスポットライト
            else if (auto* spotLight =
                dynamic_cast<SpotLightComponent*>(
                    component.get()))
            {
                // 編集中の色
                auto color = spotLight->Color();
                if (ImGui::ColorEdit3("ライト色", &color.x))
                {
                    spotLight->SetColor(color);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 編集中の光源や効果の強度
                float intensity = spotLight->Intensity();
                if (ImGui::SliderFloat(
                    "強度",
                    &intensity,
                    0.0f,
                    64.0f,
                    "%.2f"))
                {
                    spotLight->SetIntensity(intensity);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // Spot Lightの範囲
                float range = spotLight->Range();
                if (ImGui::DragFloat(
                    "範囲",
                    &range,
                    0.1f,
                    0.1f,
                    1000.0f,
                    "%.1f"))
                {
                    spotLight->SetRange(range);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // スポット光の内側角度
                float innerAngle = DirectX::XMConvertToDegrees(
                    spotLight->InnerConeAngle());
                if (ImGui::SliderFloat(
                    "内側角度",
                    &innerAngle,
                    1.0f,
                    89.0f,
                    "%.1f deg"))
                {
                    spotLight->SetInnerConeAngle(
                        DirectX::XMConvertToRadians(innerAngle));
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // スポット光の外側角度
                float outerAngle = DirectX::XMConvertToDegrees(
                    spotLight->OuterConeAngle());
                if (ImGui::SliderFloat(
                    "外側角度",
                    &outerAngle,
                    1.0f,
                    89.0f,
                    "%.1f deg"))
                {
                    spotLight->SetOuterConeAngle(
                        DirectX::XMConvertToRadians(outerAngle));
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // スポット光の影設定
                bool spotCastsShadows =
                    spotLight->CastsShadows();
                if (ImGui::Checkbox(
                        "影を落とす##SpotLight",
                        &spotCastsShadows))
                {
                    spotLight->SetCastsShadows(
                        spotCastsShadows);
                    RecordHistory();
                }
                if (spotCastsShadows)
                {
                    // スポット光の影の濃さ
                    float spotShadowStrength =
                        spotLight->ShadowStrength();
                    if (ImGui::SliderFloat(
                        "影の濃さ##SpotLight",
                        &spotShadowStrength,
                        0.0f,
                        1.0f,
                        "%.2f"))
                    {
                        spotLight->SetShadowStrength(
                            spotShadowStrength);
                    }
                    if (ImGui::
                        IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }
                    // スポット光の影バイアス
                    float spotShadowBias =
                        spotLight->ShadowBias();
                    if (ImGui::SliderFloat(
                        "影バイアス##SpotLight",
                        &spotShadowBias,
                        0.0f,
                        0.02f,
                        "%.4f"))
                    {
                        spotLight->SetShadowBias(
                            spotShadowBias);
                    }
                    if (ImGui::
                        IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }
                    ImGui::TextDisabled(
                        "影を落とせるスポットライトは"
                        "同時に4灯です");
                }

                ImGui::TextDisabled(
                    "Transformの回転で方向を変更します。"
                    "有効な先頭8灯まで描画されます。");
            }
            // 現在編集する2D Box Collider
            else if (auto* collider2D =
                dynamic_cast<BoxCollider2DComponent*>(component.get()))
            {
                // Colliderまたは描画サイズ
                auto size = collider2D->Size();
                if (ImGui::DragFloat2("サイズ", &size.x, 0.01f))
                {
                    collider2D->SetSize(size);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // Colliderの中心位置ずれ
                auto offset = collider2D->Offset();
                if (ImGui::DragFloat2("オフセット", &offset.x, 0.01f))
                {
                    collider2D->SetOffset(offset);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // Collider設定またはAnimation Trigger
                bool trigger = collider2D->IsTrigger();
                if (ImGui::Checkbox("トリガー", &trigger))
                {
                    collider2D->SetTrigger(trigger);
                    RecordHistory();
                }

                // Colliderの衝突レイヤー
                std::uint32_t layer = collider2D->Layer();
                if (DrawCollisionLayerCombo(
                    "レイヤー",
                    m_projectSettings.physics.layerNames,
                    layer))
                {
                    collider2D->SetLayer(layer);
                    RecordHistory();
                }

                // Colliderの衝突マスク
                std::uint32_t mask =
                    collider2D->CollisionMask();
                if (DrawCollisionMaskCombo(
                    "衝突マスク",
                    m_projectSettings.physics.layerNames,
                    mask))
                {
                    collider2D->SetCollisionMask(mask);
                    RecordHistory();
                }

                // Colliderの物理材質
                auto material = collider2D->Material();
                if (ImGui::SliderFloat(
                    "摩擦係数",
                    &material.friction,
                    0.0f,
                    4.0f))
                {
                    collider2D->SetMaterial(material);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                material = collider2D->Material();
                if (ImGui::SliderFloat(
                    "反発係数",
                    &material.restitution,
                    0.0f,
                    1.0f))
                {
                    collider2D->SetMaterial(material);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
            }
            // 現在編集する2D円Collider
            else if (auto* circle2D =
                dynamic_cast<CircleCollider2DComponent*>(
                    component.get()))
            {
                // 円Colliderの半径
                float circleRadius = circle2D->Radius();
                if (ImGui::DragFloat(
                        "半径##Circle2D",
                        &circleRadius, 0.01f))
                {
                    circle2D->SetRadius(circleRadius);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                // 円Colliderの位置ずれ
                auto circleOffset = circle2D->Offset();
                if (ImGui::DragFloat2(
                        "オフセット##Circle2D",
                        &circleOffset.x, 0.01f))
                {
                    circle2D->SetOffset(circleOffset);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                // 円Colliderのトリガー設定
                bool circleTrigger =
                    circle2D->IsTrigger();
                if (ImGui::Checkbox(
                        "トリガー##Circle2D",
                        &circleTrigger))
                {
                    circle2D->SetTrigger(circleTrigger);
                    RecordHistory();
                }
                // 円Colliderの衝突レイヤー
                std::uint32_t circleLayer =
                    circle2D->Layer();
                if (DrawCollisionLayerCombo(
                    "レイヤー##Circle2D",
                    m_projectSettings.physics.layerNames,
                    circleLayer))
                {
                    circle2D->SetLayer(circleLayer);
                    RecordHistory();
                }
                // 円Colliderの衝突マスク
                std::uint32_t circleMask =
                    circle2D->CollisionMask();
                if (DrawCollisionMaskCombo(
                    "衝突マスク##Circle2D",
                    m_projectSettings.physics.layerNames,
                    circleMask))
                {
                    circle2D->SetCollisionMask(circleMask);
                    RecordHistory();
                }
                // 円Colliderの物理材質
                auto circleMaterial =
                    circle2D->Material();
                if (ImGui::SliderFloat(
                    "摩擦係数##Circle2D",
                    &circleMaterial.friction,
                    0.0f,
                    4.0f))
                {
                    circle2D->SetMaterial(
                        circleMaterial);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                circleMaterial = circle2D->Material();
                if (ImGui::SliderFloat(
                    "反発係数##Circle2D",
                    &circleMaterial.restitution,
                    0.0f,
                    1.0f))
                {
                    circle2D->SetMaterial(
                        circleMaterial);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
            }
            // 現在編集する2D多角形Collider
            else if (auto* polygon2D =
                dynamic_cast<
                    PolygonCollider2DComponent*>(
                        component.get()))
            {
                // 多角形Colliderの位置ずれ
                auto polygonOffset = polygon2D->Offset();
                if (ImGui::DragFloat2(
                        "オフセット##Polygon2D",
                        &polygonOffset.x, 0.01f))
                {
                    polygon2D->SetOffset(polygonOffset);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                // 多角形Colliderのトリガー設定
                bool polygonTrigger =
                    polygon2D->IsTrigger();
                if (ImGui::Checkbox(
                        "トリガー##Polygon2D",
                        &polygonTrigger))
                {
                    polygon2D->SetTrigger(polygonTrigger);
                    RecordHistory();
                }
                // 多角形Colliderの衝突レイヤー
                std::uint32_t polygonLayer =
                    polygon2D->Layer();
                if (DrawCollisionLayerCombo(
                    "レイヤー##Polygon2D",
                    m_projectSettings.physics.layerNames,
                    polygonLayer))
                {
                    polygon2D->SetLayer(polygonLayer);
                    RecordHistory();
                }
                // 多角形Colliderの衝突マスク
                std::uint32_t polygonMask =
                    polygon2D->CollisionMask();
                if (DrawCollisionMaskCombo(
                    "衝突マスク##Polygon2D",
                    m_projectSettings.physics.layerNames,
                    polygonMask))
                {
                    polygon2D->SetCollisionMask(polygonMask);
                    RecordHistory();
                }
                // 多角形Colliderの物理材質
                auto polygonMaterial =
                    polygon2D->Material();
                if (ImGui::SliderFloat(
                    "摩擦係数##Polygon2D",
                    &polygonMaterial.friction,
                    0.0f,
                    4.0f))
                {
                    polygon2D->SetMaterial(
                        polygonMaterial);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                polygonMaterial = polygon2D->Material();
                if (ImGui::SliderFloat(
                    "反発係数##Polygon2D",
                    &polygonMaterial.restitution,
                    0.0f,
                    1.0f))
                {
                    polygon2D->SetMaterial(
                        polygonMaterial);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                ImGui::Separator();
                ImGui::Text(
                    "頂点 (%zu)",
                    polygon2D->Vertices().size());
                // 多角形Colliderの頂点一覧
                const auto polygonVertices =
                    polygon2D->Vertices();
                // 削除する頂点の添字
                int polygonRemoveIndex = -1;
                // 現在処理する項目の添字
                for (std::size_t index{};
                    index < polygonVertices.size();
                    ++index)
                {
                    ImGui::PushID(
                        static_cast<int>(index));
                    // 編集中の頂点座標
                    auto vertex = polygonVertices[index];
                    if (ImGui::DragFloat2(
                        "##polygonVertex",
                        &vertex.x,
                        0.05f))
                    {
                        polygon2D->SetVertex(index, vertex);
                    }
                    if (ImGui::IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("削除"))
                    {
                        polygonRemoveIndex =
                            static_cast<int>(index);
                    }
                    ImGui::PopID();
                }
                if (polygonRemoveIndex >= 0)
                {
                    polygon2D->RemoveVertex(
                        static_cast<std::size_t>(
                            polygonRemoveIndex));
                    RecordHistory();
                }
                if (ImGui::Button("頂点を追加##Polygon2D"))
                {
                    polygon2D->AddVertex();
                    RecordHistory();
                }
            }
            // 現在編集する3D Box Collider
            else if (auto* collider3D =
                dynamic_cast<BoxCollider3DComponent*>(component.get()))
            {
                // Colliderまたは描画サイズ
                auto size = collider3D->Size();
                if (ImGui::DragFloat3("サイズ", &size.x, 0.01f))
                {
                    collider3D->SetSize(size);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // Colliderの中心位置ずれ
                auto offset = collider3D->Offset();
                if (ImGui::DragFloat3("オフセット", &offset.x, 0.01f))
                {
                    collider3D->SetOffset(offset);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // Collider設定またはAnimation Trigger
                bool trigger = collider3D->IsTrigger();
                if (ImGui::Checkbox("トリガー", &trigger))
                {
                    collider3D->SetTrigger(trigger);
                    RecordHistory();
                }

                // Colliderの衝突レイヤー
                std::uint32_t layer = collider3D->Layer();
                if (DrawCollisionLayerCombo(
                    "レイヤー",
                    m_projectSettings.physics.layerNames,
                    layer))
                {
                    collider3D->SetLayer(layer);
                    RecordHistory();
                }

                // Colliderの衝突マスク
                std::uint32_t mask =
                    collider3D->CollisionMask();
                if (DrawCollisionMaskCombo(
                    "衝突マスク",
                    m_projectSettings.physics.layerNames,
                    mask))
                {
                    collider3D->SetCollisionMask(mask);
                    RecordHistory();
                }

                // Colliderの物理材質
                auto material = collider3D->Material();
                if (ImGui::SliderFloat(
                    "摩擦係数",
                    &material.friction,
                    0.0f,
                    4.0f))
                {
                    collider3D->SetMaterial(material);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                material = collider3D->Material();
                if (ImGui::SliderFloat(
                    "反発係数",
                    &material.restitution,
                    0.0f,
                    1.0f))
                {
                    collider3D->SetMaterial(material);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
            }
            // 現在編集するカプセルCollider
            else if (auto* capsule =
                dynamic_cast<
                    CapsuleCollider3DComponent*>(
                        component.get()))
            {
                // ColliderまたはCharacter Controllerの半径
                float radius = capsule->Radius();
                if (ImGui::DragFloat(
                    "半径",
                    &radius,
                    0.01f,
                    0.01f,
                    1000.0f))
                {
                    capsule->SetRadius(radius);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // ColliderまたはControllerの高さ
                float height = capsule->Height();
                if (ImGui::DragFloat(
                    "高さ",
                    &height,
                    0.01f,
                    0.02f,
                    2000.0f))
                {
                    capsule->SetHeight(height);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // Colliderの中心位置ずれ
                auto offset = capsule->Offset();
                if (ImGui::DragFloat3(
                    "オフセット",
                    &offset.x, 0.01f))
                {
                    capsule->SetOffset(offset);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // Collider設定またはAnimation Trigger
                bool trigger = capsule->IsTrigger();
                if (ImGui::Checkbox("トリガー", &trigger))
                {
                    capsule->SetTrigger(trigger);
                    RecordHistory();
                }

                // Colliderの衝突レイヤー
                std::uint32_t layer = capsule->Layer();
                if (DrawCollisionLayerCombo(
                    "レイヤー",
                    m_projectSettings.physics.layerNames,
                    layer))
                {
                    capsule->SetLayer(layer);
                    RecordHistory();
                }

                // Colliderの衝突マスク
                std::uint32_t mask =
                    capsule->CollisionMask();
                if (DrawCollisionMaskCombo(
                    "衝突マスク",
                    m_projectSettings.physics.layerNames,
                    mask))
                {
                    capsule->SetCollisionMask(mask);
                    RecordHistory();
                }

                // Colliderの物理材質
                auto material = capsule->Material();
                if (ImGui::SliderFloat(
                    "摩擦係数",
                    &material.friction,
                    0.0f,
                    4.0f))
                {
                    capsule->SetMaterial(material);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                material = capsule->Material();
                if (ImGui::SliderFloat(
                    "反発係数",
                    &material.restitution,
                    0.0f,
                    1.0f))
                {
                    capsule->SetMaterial(material);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
            }
            // 現在編集する球Collider
            else if (auto* sphere =
                dynamic_cast<
                    SphereCollider3DComponent*>(
                        component.get()))
            {
                // ColliderまたはCharacter Controllerの半径
                float radius = sphere->Radius();
                if (ImGui::DragFloat(
                    "半径",
                    &radius,
                    0.01f,
                    0.01f,
                    1000.0f))
                {
                    sphere->SetRadius(radius);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // Colliderの中心位置ずれ
                auto offset = sphere->Offset();
                if (ImGui::DragFloat3(
                    "オフセット",
                    &offset.x, 0.01f))
                {
                    sphere->SetOffset(offset);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // Collider設定またはAnimation Trigger
                bool trigger = sphere->IsTrigger();
                if (ImGui::Checkbox(
                    "トリガー",
                    &trigger))
                {
                    sphere->SetTrigger(trigger);
                    RecordHistory();
                }

                // Colliderの衝突レイヤー
                std::uint32_t layer = sphere->Layer();
                if (DrawCollisionLayerCombo(
                    "レイヤー",
                    m_projectSettings.physics.layerNames,
                    layer))
                {
                    sphere->SetLayer(layer);
                    RecordHistory();
                }

                // Colliderの衝突マスク
                std::uint32_t mask =
                    sphere->CollisionMask();
                if (DrawCollisionMaskCombo(
                    "衝突マスク",
                    m_projectSettings.physics.layerNames,
                    mask))
                {
                    sphere->SetCollisionMask(mask);
                    RecordHistory();
                }

                // Colliderの物理材質
                auto material = sphere->Material();
                if (ImGui::SliderFloat(
                    "摩擦係数",
                    &material.friction,
                    0.0f,
                    4.0f))
                {
                    sphere->SetMaterial(material);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                material = sphere->Material();
                if (ImGui::SliderFloat(
                    "反発係数",
                    &material.restitution,
                    0.0f,
                    1.0f))
                {
                    sphere->SetMaterial(material);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
            }
            // 現在編集する凸包Collider
            else if (auto* hull =
                dynamic_cast<
                    ConvexHullCollider3DComponent*>(
                        component.get()))
            {
                // 凸包Colliderの位置ずれ
                auto hullOffset = hull->Offset();
                if (ImGui::DragFloat3(
                    "オフセット",
                    &hullOffset.x, 0.01f))
                {
                    hull->SetOffset(hullOffset);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 凸包Colliderのトリガー設定
                bool hullTrigger = hull->IsTrigger();
                if (ImGui::Checkbox(
                    "トリガー",
                    &hullTrigger))
                {
                    hull->SetTrigger(hullTrigger);
                    RecordHistory();
                }

                // 凸包Colliderの衝突レイヤー
                std::uint32_t hullLayer = hull->Layer();
                if (DrawCollisionLayerCombo(
                    "レイヤー",
                    m_projectSettings.physics.layerNames,
                    hullLayer))
                {
                    hull->SetLayer(hullLayer);
                    RecordHistory();
                }

                // 凸包Colliderの衝突マスク
                std::uint32_t hullMask =
                    hull->CollisionMask();
                if (DrawCollisionMaskCombo(
                    "衝突マスク",
                    m_projectSettings.physics.layerNames,
                    hullMask))
                {
                    hull->SetCollisionMask(hullMask);
                    RecordHistory();
                }

                // 凸包Colliderの物理材質
                auto hullMaterial = hull->Material();
                if (ImGui::SliderFloat(
                    "摩擦係数",
                    &hullMaterial.friction,
                    0.0f,
                    4.0f))
                {
                    hull->SetMaterial(hullMaterial);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                hullMaterial = hull->Material();
                if (ImGui::SliderFloat(
                    "反発係数",
                    &hullMaterial.restitution,
                    0.0f,
                    1.0f))
                {
                    hull->SetMaterial(hullMaterial);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                ImGui::Separator();
                ImGui::Text(
                    "頂点 (%zu)",
                    hull->Points().size());
                // 凸包Colliderの頂点一覧
                const auto hullPoints = hull->Points();
                // 削除する頂点の添字
                int hullRemoveIndex = -1;
                // 現在処理する項目の添字
                for (std::size_t index{};
                    index < hullPoints.size();
                    ++index)
                {
                    ImGui::PushID(
                        static_cast<int>(index));
                    // 編集中の凸包頂点
                    auto point = hullPoints[index];
                    if (ImGui::DragFloat3(
                        "##hullPoint",
                        &point.x,
                        0.05f))
                    {
                        hull->SetPoint(index, point);
                    }
                    if (ImGui::IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("削除"))
                    {
                        hullRemoveIndex =
                            static_cast<int>(index);
                    }
                    ImGui::PopID();
                }
                if (hullRemoveIndex >= 0)
                {
                    hull->RemovePoint(
                        static_cast<std::size_t>(
                            hullRemoveIndex));
                    RecordHistory();
                }
                if (ImGui::Button("頂点を追加"))
                {
                    hull->AddPoint();
                    RecordHistory();
                }
            }
            // 現在編集するMesh Collider
            else if (auto* meshCollider =
                dynamic_cast<
                    MeshCollider3DComponent*>(
                        component.get()))
            {
                if (!meshCollider->ModelPath().empty())
                {
                    ImGui::TextWrapped(
                        "モデル: %s",
                        meshCollider->ModelPath()
                            .u8string().c_str());
                }
                else
                {
                    ImGui::TextDisabled(
                        "モデル未設定");
                }
                if (meshCollider->HasMesh())
                {
                    ImGui::TextDisabled(
                        "三角形数: %zu",
                        meshCollider->TriangleCount());
                }
                else if (!meshCollider->LastError()
                    .empty())
                {
                    ImGui::TextWrapped(
                        "読み込みエラー: %s",
                        meshCollider->LastError()
                            .c_str());
                }
                if (ImGui::Button(
                        "ModelRendererと同期##MeshCollider"))
                {
                    // モデル参照元のRenderer
                    if (const auto* renderer =
                        selected->GetComponent<
                            ModelRendererComponent>())
                    {
                        meshCollider->SetModelPath(
                            renderer->ModelPath());
                        RecordHistory();
                    }
                    else
                    {
                        SetStatus(
                            "ModelRendererがありません",
                            true);
                    }
                }
                ImGui::SameLine();
                if (ImGui::Button(
                        "モデルを解除##MeshCollider"))
                {
                    meshCollider->SetModelPath({});
                    RecordHistory();
                }
                // Mesh Colliderの位置ずれ
                auto meshOffset =
                    meshCollider->Offset();
                if (ImGui::DragFloat3(
                        "オフセット##MeshCollider",
                        &meshOffset.x,
                        0.05f))
                {
                    meshCollider->SetOffset(meshOffset);
                }
                if (ImGui::
                    IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                // Mesh Colliderのトリガー設定
                bool meshTrigger =
                    meshCollider->IsTrigger();
                if (ImGui::Checkbox(
                        "トリガー##MeshCollider",
                        &meshTrigger))
                {
                    meshCollider->SetTrigger(
                        meshTrigger);
                    RecordHistory();
                }
                // Mesh Colliderの衝突レイヤー
                std::uint32_t meshLayer =
                    meshCollider->Layer();
                if (DrawCollisionLayerCombo(
                    "レイヤー##MeshCollider",
                    m_projectSettings.physics.layerNames,
                    meshLayer))
                {
                    meshCollider->SetLayer(meshLayer);
                    RecordHistory();
                }
                // Mesh Colliderの衝突マスク
                std::uint32_t meshMask =
                    meshCollider->CollisionMask();
                if (DrawCollisionMaskCombo(
                    "衝突マスク##MeshCollider",
                    m_projectSettings.physics.layerNames,
                    meshMask))
                {
                    meshCollider->SetCollisionMask(
                        meshMask);
                    RecordHistory();
                }
                // Mesh Colliderの摩擦係数
                float meshFriction =
                    meshCollider->Material().friction;
                if (ImGui::SliderFloat(
                        "摩擦##MeshCollider",
                        &meshFriction,
                        0.0f,
                        1.0f))
                {
                    // Colliderの物理材質
                    auto material =
                        meshCollider->Material();
                    material.friction = meshFriction;
                    meshCollider->SetMaterial(material);
                }
                if (ImGui::
                    IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                // Mesh Colliderの反発係数
                float meshRestitution =
                    meshCollider->Material()
                        .restitution;
                if (ImGui::SliderFloat(
                        "反発##MeshCollider",
                        &meshRestitution,
                        0.0f,
                        1.0f))
                {
                    // Colliderの物理材質
                    auto material =
                        meshCollider->Material();
                    material.restitution =
                        meshRestitution;
                    meshCollider->SetMaterial(material);
                }
                if (ImGui::
                    IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                ImGui::TextDisabled(
                    "静的なステージ用です。Rigidbodyと"
                    "併用しないでください");
            }
            // 現在編集するNavMesh
            else if (auto* navMesh =
                dynamic_cast<
                    NavMeshComponent*>(
                        component.get()))
            {
                // NavMeshの幅と奥行き
                auto surfaceSize =
                    navMesh->SurfaceSize();
                if (ImGui::DragFloat2(
                        "Surfaceサイズ X/Z",
                        &surfaceSize.x,
                        0.5f,
                        1.0f,
                        4096.0f,
                        "%.1f"))
                {
                    navMesh->SetSurfaceSize(
                        surfaceSize);
                }
                if (ImGui::
                    IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // NavMesh格子のセル辺長
                float cellSize =
                    navMesh->CellSize();
                if (ImGui::DragFloat(
                        "セルサイズ",
                        &cellSize,
                        0.05f,
                        0.1f,
                        64.0f,
                        "%.2f"))
                {
                    navMesh->SetCellSize(
                        cellSize);
                }
                if (ImGui::
                    IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // NavMesh Agentの半径
                float agentRadius =
                    navMesh->AgentRadius();
                if (ImGui::DragFloat(
                        "Agent半径",
                        &agentRadius,
                        0.05f,
                        0.0f,
                        32.0f,
                        "%.2f"))
                {
                    navMesh->
                        SetAgentRadius(
                            agentRadius);
                }
                if (ImGui::
                    IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // NavMesh Agentの高さ
                float agentHeight =
                    navMesh->AgentHeight();
                if (ImGui::DragFloat(
                        "Agent高さ",
                        &agentHeight,
                        0.05f,
                        0.1f,
                        64.0f,
                        "%.2f"))
                {
                    navMesh->
                        SetAgentHeight(
                            agentHeight);
                }
                if (ImGui::
                    IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                ImGui::Text(
                    "Grid: %u x %u",
                    navMesh->GridWidth(),
                    navMesh->GridDepth());
                ImGui::Text(
                    "状態: %s / 障害セル: %zu",
                    navMesh->IsBaked()
                        ? "Baked"
                        : "未Bake",
                    navMesh->
                        BlockedCellCount());

                if (ImGui::Button(
                        "3D ColliderからBake",
                        ImVec2{
                            -1.0f,
                            0.0f }))
                {
                    std::vector<Bounds3D>
                        obstacles;
                    for (const auto&
                        object :
                        m_scene.GameObjects())
                    {
                        if (object.get()
                                == selected
                            || !object->
                                IsEnabled())
                        {
                            continue;
                        }
                        // 有効な非トリガーBox Collider
                        const auto* collider =
                            object->GetComponent<
                                BoxCollider3DComponent>();
                        if (collider != nullptr
                            && collider->
                                IsEnabled()
                            && !collider->
                                IsTrigger())
                        {
                            obstacles.push_back(
                                collider->
                                    WorldBounds());
                        }
                        // 有効な非トリガーカプセルCollider
                        const auto* obstacleCapsule =
                            object->GetComponent<
                                CapsuleCollider3DComponent>();
                        if (obstacleCapsule != nullptr
                            && obstacleCapsule->IsEnabled()
                            && !obstacleCapsule->IsTrigger())
                        {
                            obstacles.push_back(
                                obstacleCapsule->WorldBounds());
                        }
                        // 有効な非トリガー球Collider
                        const auto* obstacleSphere =
                            object->GetComponent<
                                SphereCollider3DComponent>();
                        if (obstacleSphere != nullptr
                            && obstacleSphere->IsEnabled()
                            && !obstacleSphere->IsTrigger())
                        {
                            obstacles.push_back(
                                obstacleSphere->WorldBounds());
                        }
                        // 有効な非トリガー凸包Collider
                        const auto* obstacleHull =
                            object->GetComponent<
                                ConvexHullCollider3DComponent>();
                        if (obstacleHull != nullptr
                            && obstacleHull->IsEnabled()
                            && !obstacleHull->IsTrigger())
                        {
                            obstacles.push_back(
                                obstacleHull->WorldBounds());
                        }
                        // メッシュ読込済みのCollider
                        const auto* obstacleMesh =
                            object->GetComponent<
                                MeshCollider3DComponent>();
                        if (obstacleMesh != nullptr
                            && obstacleMesh->IsEnabled()
                            && !obstacleMesh->IsTrigger()
                            && obstacleMesh->HasMesh())
                        {
                            obstacles.push_back(
                                obstacleMesh
                                    ->WorldBounds());
                        }
                    }
                    navMesh->Bake(obstacles);
                    RecordHistory();
                    SetStatus(
                        "NavMeshをBakeしました: "
                        + std::to_string(
                            navMesh->
                                BlockedCellCount())
                        + " 障害セル");
                }
                ImGui::TextDisabled(
                    "赤=障害物、青=歩行可能。SurfaceのY位置が歩行面です。");
            }
            // 現在編集するNavMesh Agent
            else if (auto* agent =
                dynamic_cast<
                    NavMeshAgentComponent*>(
                        component.get()))
            {
                // 移動またはアニメーション速度
                float speed = agent->Speed();
                if (ImGui::DragFloat(
                        "移動速度",
                        &speed,
                        0.1f,
                        0.0f,
                        1000.0f,
                        "%.2f"))
                {
                    agent->SetSpeed(speed);
                }
                if (ImGui::
                    IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 目的地で停止する距離
                float stoppingDistance =
                    agent->
                        StoppingDistance();
                if (ImGui::DragFloat(
                        "停止距離",
                        &stoppingDistance,
                        0.01f,
                        0.0f,
                        100.0f,
                        "%.2f"))
                {
                    agent->
                        SetStoppingDistance(
                            stoppingDistance);
                }
                if (ImGui::
                    IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 経路へ向きを合わせるか
                bool rotateToPath =
                    agent->RotateToPath();
                if (ImGui::Checkbox(
                        "進行方向へ回転",
                        &rotateToPath))
                {
                    agent->SetRotateToPath(
                        rotateToPath);
                    RecordHistory();
                }

                // Agentの経路目標位置
                auto destination =
                    agent->Destination();
                if (ImGui::DragFloat3(
                        "目的地",
                        &destination.x, 0.01f))
                {
                    agent->SetPath(
                        destination,
                        {});
                }
                if (ImGui::
                    IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                if (ImGui::Button(
                        "経路を計算",
                        ImVec2{
                            -1.0f,
                            0.0f }))
                {
                    NavMeshComponent*
                        activeNavMesh{};
                    for (const auto&
                        object :
                        m_scene.GameObjects())
                    {
                        // GameObjectまたはアセット候補
                        auto* candidate =
                            object->GetComponent<
                                NavMeshComponent>();
                        if (object->
                                IsEnabled()
                            && candidate != nullptr
                            && candidate->
                                IsEnabled()
                            && candidate->
                                IsBaked())
                        {
                            activeNavMesh =
                                candidate;
                            break;
                        }
                    }
                    if (activeNavMesh
                            == nullptr)
                    {
                        SetStatus(
                            "Bake済みNavMeshがありません",
                            true);
                    }
                    else if (agent->
                        SetDestination(
                            agent->
                                Destination(),
                            *activeNavMesh))
                    {
                        RecordHistory();
                        SetStatus(
                            "A*経路を計算しました: "
                            + std::to_string(
                                agent->
                                    Path().size())
                            + " waypoint");
                    }
                    else
                    {
                        SetStatus(
                            "目的地へ到達できる経路がありません",
                            true);
                    }
                }
                ImGui::Text(
                    "Path: %zu waypoint / %s",
                    agent->Path().size(),
                    agent->HasArrived()
                        ? "停止"
                        : "移動待機");
                ImGui::TextDisabled(
                    "経路計算後にPlayすると黄色い経路に沿って移動します。");
            }
            else if (DrawUIComponentInspector(*component, UIInspectorContext{
                m_selectedAsset,
                m_graphics.UIWidth(),
                m_graphics.UIHeight(),
                [this] { RecordHistory(); },
                [this](const std::string& message, const bool error)
                {
                    SetStatus(message, error);
                },
                [this](const char* id, const std::string& current)
                {
                    return DrawRenderTexturePicker(id, current);
                } }))
            {
                // UI編集後の削除・並び替え・Undoは共通処理へ委譲します。
            }
            // 現在編集する2D Particle
            else if (auto* particles2D =
                dynamic_cast<
                    SpriteParticles2DComponent*>(
                        component.get()))
            {
                ImGui::Text(
                    "Active: %zu / %u",
                    particles2D->ActiveParticleCount(),
                    particles2D->MaxParticles());
                if (ImGui::Button("Burst 8##SpriteParticles2D"))
                {
                    particles2D->Emit(8);
                }
                ImGui::SameLine();
                if (ImGui::Button("Burst 32##SpriteParticles2D"))
                {
                    particles2D->Emit(32);
                }
                ImGui::SameLine();
                if (ImGui::Button("Clear##SpriteParticles2D"))
                {
                    particles2D->Clear();
                }

                // Particle Systemの最大数
                int maxParticles = static_cast<int>(
                    particles2D->MaxParticles());
                if (ImGui::SliderInt(
                        "Max Particles##SpriteParticles2D",
                        &maxParticles,
                        1,
                        4096))
                {
                    particles2D->SetMaxParticles(
                        static_cast<std::uint32_t>(maxParticles));
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 2D Particleの寿命範囲
                auto lifetime2D = particles2D->Lifetime();
                if (ImGui::DragFloat2(
                        "Lifetime Min / Max##SpriteParticles2D",
                        &lifetime2D.x,
                        0.01f,
                        0.01f,
                        120.0f,
                        "%.2f"))
                {
                    particles2D->SetLifetime(lifetime2D);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 2D Particleの初速範囲
                auto speed2D = particles2D->StartSpeed();
                if (ImGui::DragFloat2(
                        "Speed Min / Max##SpriteParticles2D",
                        &speed2D.x,
                        1.0f,
                        0.0f,
                        10000.0f,
                        "%.1f"))
                {
                    particles2D->SetStartSpeed(speed2D);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 2D Particleの開始サイズ範囲
                auto size2D = particles2D->StartSize();
                if (ImGui::DragFloat2(
                        "Start Size Min / Max##SpriteParticles2D",
                        &size2D.x,
                        0.25f,
                        0.001f,
                        1000.0f,
                        "%.2f"))
                {
                    particles2D->SetStartSize(size2D);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 2D Particleのサイズ増加量
                float growth2D = particles2D->SizeGrowth();
                if (ImGui::DragFloat(
                        "Size Growth##SpriteParticles2D",
                        &growth2D,
                        0.25f,
                        -10000.0f,
                        10000.0f,
                        "%.2f"))
                {
                    particles2D->SetSizeGrowth(growth2D);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 2D Particleの重力
                auto gravity2D = particles2D->Gravity();
                if (ImGui::DragFloat2(
                        "Gravity##SpriteParticles2D",
                        &gravity2D.x,
                        1.0f,
                        -10000.0f,
                        10000.0f,
                        "%.1f"))
                {
                    particles2D->SetGravity(gravity2D);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 2D Particleの空気抵抗
                float drag2D = particles2D->Drag();
                if (ImGui::DragFloat(
                        "Air Drag##SpriteParticles2D",
                        &drag2D,
                        0.01f,
                        0.0f,
                        100.0f,
                        "%.2f"))
                {
                    particles2D->SetDrag(drag2D);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 2D Particleの開始色
                auto startColor2D = particles2D->StartColor();
                if (ImGui::ColorEdit4(
                        "Start Color##SpriteParticles2D",
                        &startColor2D.x))
                {
                    particles2D->SetStartColor(startColor2D);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                // 2D Particleの終了色
                auto endColor2D = particles2D->EndColor();
                if (ImGui::ColorEdit4(
                        "End Color##SpriteParticles2D",
                        &endColor2D.x))
                {
                    particles2D->SetEndColor(endColor2D);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 2D Particleの描画順
                int sortOrder2D = particles2D->SortOrder();
                if (ImGui::DragInt(
                        "Sort Order##SpriteParticles2D",
                        &sortOrder2D))
                {
                    particles2D->SetSortOrder(sortOrder2D);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 2D Particleのテクスチャパス
                const auto texturePath2D =
                    PathToUtf8(particles2D->TexturePath());
                ImGui::TextWrapped(
                    "Texture: %s",
                    texturePath2D.empty()
                        ? "(white square)"
                        : texturePath2D.c_str());
                // 2D Particleの内蔵テクスチャ候補
                const char* builtInTextureNames2D[] = {
                    "Custom / current",
                    "builtin/circle",
                    "builtin/triangle",
                    "builtin/ring"
                };
                // 選択中の内蔵テクスチャ番号
                int builtInTexture2D = 0;
                // 比較用に正規化したテクスチャパス
                auto normalizedTexturePath2D =
                    Lowercase(texturePath2D);
                std::ranges::replace(
                    normalizedTexturePath2D,
                    '\\',
                    '/');
                // 現在処理する項目の添字
                for (int index = 1;
                    index < static_cast<int>(
                        std::size(builtInTextureNames2D));
                    ++index)
                {
                    if (normalizedTexturePath2D
                        == builtInTextureNames2D[index])
                    {
                        builtInTexture2D = index;
                        break;
                    }
                }
                if (ImGui::Combo(
                        "Built-in Texture##SpriteParticles2D",
                        &builtInTexture2D,
                        builtInTextureNames2D,
                        static_cast<int>(
                            std::size(builtInTextureNames2D)))
                    && builtInTexture2D > 0)
                {
                    particles2D->SetTexturePath(
                        PathFromUtf8(
                            builtInTextureNames2D[builtInTexture2D]));
                    RecordHistory();
                }
                ImGui::BeginDisabled(
                    !IsTextureAsset(m_selectedAsset));
                if (ImGui::Button(
                        "Use Selected Texture##SpriteParticles2D"))
                {
                    particles2D->SetTexturePath(m_selectedAsset);
                    RecordHistory();
                }
                ImGui::EndDisabled();
                if (!texturePath2D.empty())
                {
                    ImGui::SameLine();
                    if (ImGui::Button(
                            "Clear Texture##SpriteParticles2D"))
                    {
                        particles2D->SetTexturePath({});
                        RecordHistory();
                    }
                }
            }
            // 現在編集するParticle System
            else if (auto* particles =
                dynamic_cast<
                    ParticleSystemComponent*>(
                        component.get()))
            {
                ImGui::Text(
                    "Active: %zu / %u",
                    particles->
                        ActiveParticleCount(),
                    particles->MaxParticles());

                if (ImGui::Button(
                        "再生"))
                {
                    particles->Play();
                }
                ImGui::SameLine();
                if (ImGui::Button(
                        "停止"))
                {
                    particles->Stop(false);
                }
                ImGui::SameLine();
                if (ImGui::Button(
                        "リスタート"))
                {
                    particles->Restart();
                }
                ImGui::SameLine();
                if (ImGui::Button(
                        "Burst 32"))
                {
                    particles->Emit(32);
                }

                // Particle Systemの最大数
                int maxParticles =
                    static_cast<int>(
                        particles->
                            MaxParticles());
                if (ImGui::SliderInt(
                        "最大Particle数",
                        &maxParticles,
                        1,
                        4096))
                {
                    particles->
                        SetMaxParticles(
                            static_cast<
                                std::uint32_t>(
                                    maxParticles));
                }
                if (ImGui::
                    IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 毎秒のParticle放出数
                float emissionRate =
                    particles->
                        EmissionRate();
                if (ImGui::DragFloat(
                        "毎秒放出数",
                        &emissionRate,
                        1.0f,
                        0.0f,
                        10000.0f,
                        "%.1f"))
                {
                    particles->
                        SetEmissionRate(
                            emissionRate);
                }
                if (ImGui::
                    IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // Animation Clipの長さ
                float duration =
                    particles->Duration();
                if (ImGui::DragFloat(
                        "Duration",
                        &duration,
                        0.1f,
                        0.01f,
                        3600.0f,
                        "%.2f"))
                {
                    particles->SetDuration(
                        duration);
                }
                if (ImGui::
                    IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // Particleを繰り返し再生するか
                bool looping =
                    particles->Looping();
                if (ImGui::Checkbox(
                        "Loop",
                        &looping))
                {
                    particles->SetLooping(
                        looping);
                    RecordHistory();
                }
                // 起動時に自動再生するか
                bool playOnStart =
                    particles->PlayOnStart();
                if (ImGui::Checkbox(
                        "Play On Start",
                        &playOnStart))
                {
                    particles->
                        SetPlayOnStart(
                            playOnStart);
                    RecordHistory();
                }
                // Particle表示またはGameObject表示
                bool preview =
                    particles->
                        PreviewInEditor();
                if (ImGui::Checkbox(
                        "Editorでプレビュー",
                        &preview))
                {
                    particles->
                        SetPreviewInEditor(
                            preview);
                    RecordHistory();
                }
                // Particleを加算描画するか
                bool additive =
                    particles->Additive();
                if (ImGui::Checkbox(
                        "加算ブレンド（発光）",
                        &additive))
                {
                    particles->SetAdditive(
                        additive);
                    RecordHistory();
                }

                // Particle描画方向の候補
                const char* renderModeNames[]{
                    "カメラ向き",
                    "水平（XZ平面）"
                };
                // 選択中のParticle描画方向
                int selectedRenderMode =
                    static_cast<int>(
                        particles->RenderMode());
                if (ImGui::Combo(
                        "描画方向",
                        &selectedRenderMode,
                        renderModeNames,
                        static_cast<int>(
                            std::size(
                                renderModeNames))))
                {
                    particles->SetRenderMode(
                        static_cast<
                            ParticleRenderMode>(
                                selectedRenderMode));
                    RecordHistory();
                }

                // Particle放出形状の候補
                const char* shapeNames[]{
                    "Cone",
                    "Sphere",
                    "Box"
                };
                // 選択中のParticle放出形状
                int selectedShape =
                    static_cast<int>(
                        particles->
                            EmitterShape());
                if (ImGui::Combo(
                        "放出形状",
                        &selectedShape,
                        shapeNames,
                        static_cast<int>(
                            std::size(
                                shapeNames))))
                {
                    particles->
                        SetEmitterShape(
                            static_cast<
                                ParticleEmitterShape>(
                                    selectedShape));
                    particles->Restart();
                    RecordHistory();
                }

                if (particles->EmitterShape()
                    == ParticleEmitterShape::
                        Cone)
                {
                    // Cone放出の角度
                    float coneDegrees =
                        DirectX::
                            XMConvertToDegrees(
                                particles->
                                    ConeAngle());
                    if (ImGui::SliderFloat(
                            "Cone角度",
                            &coneDegrees,
                            0.0f,
                            90.0f,
                            "%.1f°"))
                    {
                        particles->
                            SetConeAngle(
                                DirectX::
                                    XMConvertToRadians(
                                        coneDegrees));
                    }
                    if (ImGui::
                        IsItemDeactivatedAfterEdit())
                    {
                        particles->Restart();
                        RecordHistory();
                    }
                }
                else if (
                    particles->EmitterShape()
                    == ParticleEmitterShape::Box)
                {
                    // Box放出領域のサイズ
                    auto emitterSize =
                        particles->
                            EmitterSize();
                    if (ImGui::DragFloat3(
                            "Emitterサイズ",
                            &emitterSize.x,
                            0.05f,
                            0.0f,
                            1000.0f,
                            "%.2f"))
                    {
                        particles->
                            SetEmitterSize(
                                emitterSize);
                    }
                    if (ImGui::
                        IsItemDeactivatedAfterEdit())
                    {
                        particles->Restart();
                        RecordHistory();
                    }
                }

                // Particleの寿命範囲
                auto lifetime =
                    particles->Lifetime();
                if (ImGui::DragFloat2(
                        "寿命 Min / Max",
                        &lifetime.x,
                        0.05f,
                        0.01f,
                        120.0f,
                        "%.2f"))
                {
                    particles->
                        SetLifetime(lifetime);
                }
                if (ImGui::
                    IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // Particleの初速範囲
                auto startSpeed =
                    particles->StartSpeed();
                if (ImGui::DragFloat2(
                        "速度 Min / Max",
                        &startSpeed.x,
                        0.05f,
                        0.0f,
                        1000.0f,
                        "%.2f"))
                {
                    particles->
                        SetStartSpeed(
                            startSpeed);
                }
                if (ImGui::
                    IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // Particleの開始サイズ範囲
                auto startSize =
                    particles->StartSize();
                if (ImGui::DragFloat2(
                        "開始サイズ Min / Max",
                        &startSize.x,
                        0.01f,
                        0.001f,
                        100.0f,
                        "%.3f"))
                {
                    particles->
                        SetStartSize(
                            startSize);
                }
                if (ImGui::
                    IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // Particle終了サイズの倍率
                float endSize =
                    particles->
                        EndSizeMultiplier();
                if (ImGui::SliderFloat(
                        "終了サイズ倍率",
                        &endSize,
                        0.0f,
                        4.0f,
                        "%.2f"))
                {
                    particles->
                        SetEndSizeMultiplier(
                            endSize);
                }
                if (ImGui::
                    IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // Particle開始色
                auto startColor =
                    particles->StartColor();
                if (ImGui::ColorEdit4(
                        "開始色",
                        &startColor.x,
                        ImGuiColorEditFlags_AlphaBar))
                {
                    particles->
                        SetStartColor(
                            startColor);
                }
                if (ImGui::
                    IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // Particle終了色
                auto endColor =
                    particles->EndColor();
                if (ImGui::ColorEdit4(
                        "終了色",
                        &endColor.x,
                        ImGuiColorEditFlags_AlphaBar))
                {
                    particles->
                        SetEndColor(
                            endColor);
                }
                if (ImGui::
                    IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // ParticleまたはControllerの重力
                auto gravity =
                    particles->Gravity();
                if (ImGui::DragFloat3(
                        "重力",
                        &gravity.x,
                        0.05f,
                        -1000.0f,
                        1000.0f,
                        "%.2f"))
                {
                    particles->SetGravity(
                        gravity);
                }
                if (ImGui::
                    IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // テクスチャの参照パス
                const auto texturePath =
                    PathToUtf8(
                        particles->
                            TexturePath());
                ImGui::TextWrapped(
                    "Particle Texture: %s",
                    texturePath.empty()
                        ? "白いQuad"
                        : texturePath.c_str());
                ImGui::Button(
                    "画像をここへドロップ##Particle",
                    ImVec2{
                        -1.0f,
                        0.0f });
                if (ImGui::
                    BeginDragDropTarget())
                {
                    if (const ImGuiPayload*
                        payload =
                            ImGui::
                                AcceptDragDropPayload(
                                    AssetPayload))
                    {
                        // ドロップしたAnimationまたはControllerのパス
                        const auto droppedPath =
                            PathFromUtf8(
                                static_cast<
                                    const char*>(
                                        payload->
                                            Data));
                        if (IsTextureAsset(
                                droppedPath))
                        {
                            try
                            {
                                particles->
                                    SetTexturePath(
                                        droppedPath);
                                RecordHistory();
                                SetStatus(
                                    "Particle Textureを設定しました");
                            }
                            catch (
                                const std::
                                    exception&
                                        exception)
                            {
                                SetStatus(
                                    exception.what(),
                                    true);
                            }
                        }
                        else
                        {
                            SetStatus(
                                "画像ファイルをドロップしてください",
                                true);
                        }
                    }
                    ImGui::
                        EndDragDropTarget();
                }
                ImGui::BeginDisabled(
                    !IsTextureAsset(
                        m_selectedAsset));
                if (ImGui::Button(
                        "選択中の画像を使用",
                        ImVec2{
                            -1.0f,
                            0.0f }))
                {
                    try
                    {
                        particles->
                            SetTexturePath(
                                m_selectedAsset);
                        RecordHistory();
                        SetStatus(
                            "Particle Textureを設定しました");
                    }
                    // 失敗原因の詳細
                    catch (
                        const std::exception&
                            exception)
                    {
                        SetStatus(
                            exception.what(),
                            true);
                    }
                }
                ImGui::EndDisabled();
                if (!texturePath.empty()
                    && ImGui::Button(
                        "Particle Textureを解除"))
                {
                    particles->
                        SetTexturePath({});
                    RecordHistory();
                }

                // Particle Shaderのパス
                auto particleShader =
                    particles->ShaderPath();
                if (DrawShaderAssetSelector(
                        "Particle Shader##ParticleSystem",
                        particleShader))
                {
                    particles->SetShaderPath(
                        particleShader);
                    ApplyShaderPropertyDefaults(
                        particleShader,
                        [particles](
                            const std::size_t index,
                            const DirectX::XMFLOAT4& value)
                        {
                            particles->SetCustomParameter(
                                index,
                                value);
                        });
                    RecordHistory();
                }
                if (!particles->ShaderPath().empty())
                {
                    if (ImGui::Button(
                            "Particle Shader 再コンパイル"))
                    {
                        particles->ReloadShader();
                    }
                    ImGui::SameLine();
                    if (ImGui::Button(
                            "Particle Shader 解除"))
                    {
                        particles->SetShaderPath({});
                        RecordHistory();
                    }
                }
                if (!particles->ShaderError().empty())
                {
                    DrawShaderError(
                        particles->ShaderPath(),
                        particles->ShaderError(),
                        "ParticleShaderError");
                }

                // Particle補助テクスチャのパス
                const auto auxiliaryPath =
                    PathToUtf8(
                        particles->
                            AuxiliaryTexturePath());
                ImGui::TextWrapped(
                    "Auxiliary Texture: %s",
                    auxiliaryPath.empty()
                        ? "未設定"
                        : auxiliaryPath.c_str());
                ImGui::BeginDisabled(
                    !IsTextureAsset(
                        m_selectedAsset));
                if (ImGui::Button(
                        "選択中の画像を補助テクスチャへ",
                        ImVec2{ -1.0f, 0.0f }))
                {
                    particles->
                        SetAuxiliaryTexturePath(
                            m_selectedAsset);
                    RecordHistory();
                }
                ImGui::EndDisabled();
                if (!auxiliaryPath.empty()
                    && ImGui::Button(
                        "補助テクスチャを解除"))
                {
                    particles->
                        SetAuxiliaryTexturePath({});
                    RecordHistory();
                }

                if (ImGui::TreeNode(
                        "Particle Shader パラメータ"))
                {
                    // 現在処理する項目の添字
                    for (std::size_t index = 0;
                        index
                            < ParticleSystemComponent::
                                CustomParameterCount;
                        ++index)
                    {
                        // ShaderまたはAnimation parameter
                        auto parameter =
                            particles->
                                CustomParameter(index);
                        // 入力欄またはUI要素の表示名
                        const std::string label =
                            "Parameter "
                            + std::to_string(index + 1)
                            + "##ParticleShaderParameter"
                            + std::to_string(index);
                        if (ImGui::DragFloat4(
                                label.c_str(),
                                &parameter.x,
                                0.01f))
                        {
                            particles->
                                SetCustomParameter(
                                    index,
                                    parameter);
                        }
                        if (ImGui::
                            IsItemDeactivatedAfterEdit())
                        {
                            RecordHistory();
                        }
                    }
                    ImGui::TreePop();
                }
            }
            // 現在編集するMesh Renderer
            else if (auto* mesh = dynamic_cast<MeshRendererComponent*>(component.get()))
            {
                if (mesh->HasProceduralMesh())
                {
                    ImGui::Text(
                        "形状: 実行時メッシュ (%zu頂点 / %zu三角形)",
                        mesh->ProceduralVertices().size(),
                        mesh->ProceduralIndices().size() / 3u);
                    ImGui::TextDisabled(
                        "頂点データはScriptが再生成します（Scene保存対象外）");
                }
                else
                {
                    ImGui::Text("形状: %s", ShapeName(mesh->Shape()));
                }
                // 共有Materialの参照パス
                const auto materialPath =
                    mesh->MaterialAssetPath();
                // Material参照の表示名
                const auto materialLabel =
                    PathToUtf8(materialPath);
                ImGui::TextWrapped(
                    "Material: %s",
                    materialLabel.empty()
                        ? "（個別設定）"
                        : materialLabel.c_str());
                if (ImGui::BeginDragDropTarget())
                {
                    // ドロップしたアセット情報
                    if (const ImGuiPayload* payload =
                        ImGui::AcceptDragDropPayload(AssetPayload))
                    {
                        // ドロップしたAnimationまたはControllerのパス
                        const auto droppedPath = PathFromUtf8(
                            static_cast<const char*>(
                                payload->Data));
                        if (IsMaterialAsset(droppedPath))
                        {
                            try
                            {
                                mesh->SetMaterialAssetPath(
                                    droppedPath);
                                RecordHistory();
                                SetStatus(
                                    "Lit Materialを割り当てました");
                            }
                            // 失敗原因の詳細
                            catch (const std::exception& exception)
                            {
                                SetStatus(exception.what(), true);
                            }
                        }
                        else
                        {
                            SetStatus(
                                "Materialアセットをドロップしてください",
                                true);
                        }
                    }
                    ImGui::EndDragDropTarget();
                }

                ImGui::BeginDisabled(
                    !IsMaterialAsset(m_selectedAsset));
                if (ImGui::Button("選択Materialを割当"))
                {
                    try
                    {
                        mesh->SetMaterialAssetPath(
                            m_selectedAsset);
                        RecordHistory();
                        SetStatus(
                            "Lit Materialを割り当てました");
                    }
                    // 失敗原因の詳細
                    catch (const std::exception& exception)
                    {
                        SetStatus(exception.what(), true);
                    }
                }
                ImGui::EndDisabled();
                if (!materialPath.empty())
                {
                    if (ImGui::Button("Materialへ保存"))
                    {
                        try
                        {
                            SaveLitMaterialAsset(
                                m_graphics.Assets().ResolvePath(
                                    materialPath),
                                mesh->Material(),
                                &m_graphics.Assets().
                                    Database());
                            ReloadSharedMaterial(materialPath);
                            SetStatus(
                                "共有Materialを保存しました: "
                                + materialLabel);
                        }
                        // 失敗原因の詳細
                        catch (const std::exception& exception)
                        {
                            SetStatus(exception.what(), true);
                        }
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("再読込"))
                    {
                        try
                        {
                            mesh->ReloadMaterialAsset();
                            RecordHistory();
                            SetStatus(
                                "Materialを再読み込みしました");
                        }
                        // 失敗原因の詳細
                        catch (const std::exception& exception)
                        {
                            SetStatus(exception.what(), true);
                        }
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("個別化"))
                    {
                        mesh->SetMaterialAssetPath({});
                        RecordHistory();
                        SetStatus(
                            "Material参照を解除し、現在値を保持しました");
                    }
                    ImGui::TextDisabled(
                        "保存すると同じMaterialを使う全オブジェクトへ反映されます。");
                }

                // 編集中の色
                auto color = mesh->Color();
                if (ImGui::ColorEdit4("色", &color.x))
                {
                    mesh->SetColor(color);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 深度なし描画を有効にするか
                bool worldOverlay = mesh->IsWorldOverlay();
                if (ImGui::Checkbox(
                    "3Dオーバーレイ（深度なし）",
                    &worldOverlay))
                {
                    mesh->SetWorldOverlay(worldOverlay);
                    RecordHistory();
                }

                // 材質の粗さ
                float roughness = mesh->Roughness();
                if (ImGui::SliderFloat(
                    "粗さ",
                    &roughness,
                    0.02f,
                    1.0f,
                    "%.2f"))
                {
                    mesh->SetRoughness(roughness);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // Meshの金属度
                float meshMetallic = mesh->Metallic();
                if (ImGui::SliderFloat(
                    "メタリック",
                    &meshMetallic,
                    0.0f,
                    1.0f,
                    "%.2f"))
                {
                    mesh->SetMetallic(meshMetallic);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 法線マップの強さ
                float normalStrength =
                    mesh->NormalStrength();
                if (ImGui::SliderFloat(
                    "法線強度",
                    &normalStrength,
                    0.0f,
                    2.0f,
                    "%.2f"))
                {
                    mesh->SetNormalStrength(normalStrength);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 設定するShaderのパス
                auto shaderSelection = mesh->ShaderPath();
                if (DrawShaderAssetSelector(
                        "Shaderを選択##MeshRenderer",
                        shaderSelection,
                        true))
                {
                    mesh->SetShaderPath(shaderSelection);
                    ApplyShaderPropertyDefaults(
                        shaderSelection,
                        [mesh](
                            const std::size_t index,
                            const DirectX::XMFLOAT4& value)
                        {
                            mesh->SetCustomParameter(index, value);
                        });
                    RecordHistory();
                    SetStatus(
                        shaderSelection.empty()
                            ? "標準Lit Shaderへ戻しました"
                            : "カスタムShaderを設定しました");
                }
                // 現在のShaderパス
                const auto shaderPath =
                    PathToUtf8(mesh->ShaderPath());
                ImGui::TextWrapped(
                    "Shader: %s",
                    shaderPath.empty()
                        ? "（LamaPon Lit）"
                        : shaderPath.c_str());
                if (ImGui::BeginDragDropTarget())
                {
                    // ドロップしたアセット情報
                    if (const ImGuiPayload* payload =
                        ImGui::AcceptDragDropPayload(AssetPayload))
                    {
                        // ドロップしたAnimationまたはControllerのパス
                        const auto droppedPath = PathFromUtf8(
                            static_cast<const char*>(payload->Data));
                        // Shader割当てのエラー
                        std::string assignmentError;
                        if (IsAssignableMaterialShaderAsset(
                                m_graphics.Assets(),
                                droppedPath,
                                &assignmentError))
                        {
                            if (IsAssetSelectionChange(
                                    mesh->ShaderPath(),
                                    droppedPath))
                            {
                                mesh->SetShaderPath(droppedPath);
                                ApplyShaderPropertyDefaults(
                                    droppedPath,
                                    [mesh](
                                        const std::size_t index,
                                        const DirectX::XMFLOAT4& value)
                                    {
                                        mesh->SetCustomParameter(index, value);
                                    });
                                RecordHistory();
                                SetStatus("カスタムShaderを設定しました");
                            }
                        }
                        else
                        {
                            SetStatus(
                                IsShaderErrorPlaceholder(droppedPath)
                                    ? "このShaderはエンジンが"
                                      "「壊れている印」に使うため、"
                                      "割り当てられません"
                                    : (!assignmentError.empty()
                                        ? assignmentError
                                        : "HLSLまたはtypeがmaterialの"
                                          "Shader Manifestをドロップして"
                                          "ください"),
                                true);
                        }
                    }
                    ImGui::EndDragDropTarget();
                }
                // 選択Shaderの検証エラー
                std::string selectedShaderError;
                // 選択Shaderを割当て可能か
                const bool selectedShaderAssignable =
                    IsAssignableMaterialShaderAsset(
                        m_graphics.Assets(),
                        m_selectedAsset,
                        &selectedShaderError);
                // 選択Shaderが変更対象か
                const bool selectedShaderChanges =
                    selectedShaderAssignable
                    && IsAssetSelectionChange(
                        mesh->ShaderPath(),
                        m_selectedAsset);
                ImGui::BeginDisabled(!selectedShaderChanges);
                if (ImGui::Button("選択Shaderを設定"))
                {
                    mesh->SetShaderPath(m_selectedAsset);
                    ApplyShaderPropertyDefaults(
                        m_selectedAsset,
                        [mesh](
                            const std::size_t index,
                            const DirectX::XMFLOAT4& value)
                        {
                            mesh->SetCustomParameter(index, value);
                        });
                    RecordHistory();
                }
                // 押せない理由を出します。
                // 灰色のまま黙っていると「壊れている」と読まれます。
                if (IsShaderErrorPlaceholder(m_selectedAsset))
                {
                    showItemTooltip(
                        "このShaderはエンジンが「壊れている印」に"
                        "使うため、割り当てられません");
                }
                else if (IsShaderManifestAsset(m_selectedAsset)
                    && !selectedShaderError.empty())
                {
                    showItemTooltip(selectedShaderError.c_str());
                }
                else if (selectedShaderAssignable
                    && !selectedShaderChanges)
                {
                    showItemTooltip("このShaderは既に設定されています");
                }
                ImGui::EndDisabled();
                if (!mesh->ShaderPath().empty())
                {
                    ImGui::SameLine();
                    if (ImGui::Button("Shader再コンパイル"))
                    {
                        mesh->ReloadShader();
                        SetStatus(
                            mesh->ShaderError().empty()
                                ? "Shaderを再コンパイルしました"
                                : mesh->ShaderError(),
                            !mesh->ShaderError().empty());
                    }
                    if (ImGui::Button("標準Litへ戻す"))
                    {
                        mesh->SetShaderPath({});
                        RecordHistory();
                    }
                }
                if (!mesh->ShaderError().empty())
                {
                    DrawShaderError(
                        mesh->ShaderPath(),
                        mesh->ShaderError(),
                        "MeshShaderError");
                }
                if (m_graphics.IsShaderCompiling(
                        mesh->ShaderPath(),
                        mesh->ShaderKeywords()))
                {
                    ImGui::TextColored(
                        ImVec4{ 0.55f, 0.80f, 1.0f, 1.0f },
                        "Shaderをコンパイル中… "
                        "（出来るまで標準Litで描いています）");
                }
                if (DrawShaderKeywordToggles(
                        mesh->ShaderPath(),
                        "MeshShaderKeywords",
                        mesh->ShaderKeywords(),
                        [mesh](ShaderKeywordSet keywords)
                        {
                            mesh->SetShaderKeywords(
                                std::move(keywords));
                        }))
                {
                    RecordHistory();
                }
                if (ImGui::TreeNode("カスタムShaderパラメーター"))
                {
                    // 公開プロパティの編集結果
                    const auto edit = DrawCustomShaderParameters(
                        mesh->ShaderPath(),
                        "MeshShaderParameters",
                        [mesh](const std::size_t index)
                        {
                            return mesh->CustomParameter(
                                index);
                        },
                        [mesh](
                            const std::size_t index,
                            const DirectX::XMFLOAT4& value)
                        {
                            mesh->SetCustomParameter(
                                index,
                                value);
                        },
                        [mesh](const std::size_t index)
                        {
                            return mesh->Material()
                                .CustomTexture(index);
                        },
                        [mesh](
                            const std::size_t index,
                            std::filesystem::path path)
                        {
                            mesh->SetCustomTexturePath(
                                index,
                                std::move(path));
                        });
                    if (edit.committed)
                    {
                        RecordHistory();
                    }
                    ImGui::TreePop();
                }

                // アルベドテクスチャのパス
                const auto albedoPath =
                    PathToUtf8(mesh->AlbedoTexturePath());
                ImGui::TextWrapped(
                    "アルベド: %s",
                    albedoPath.empty()
                        ? "（白テクスチャ）"
                        : albedoPath.c_str());
                if (ImGui::BeginDragDropTarget())
                {
                    // ドロップしたアセット情報
                    if (const ImGuiPayload* payload =
                        ImGui::AcceptDragDropPayload(AssetPayload))
                    {
                        // ドロップしたAnimationまたはControllerのパス
                        const auto droppedPath = PathFromUtf8(
                            static_cast<const char*>(payload->Data));
                        if (!IsTextureAsset(droppedPath))
                        {
                            SetStatus(
                                "画像ファイルをドロップしてください",
                                true);
                        }
                        else
                        {
                            try
                            {
                                mesh->SetAlbedoTexturePath(
                                    droppedPath);
                                RecordHistory();
                                SetStatus(
                                    "アルベド画像を割り当てました");
                            }
                            // 失敗原因の詳細
                            catch (const std::exception& exception)
                            {
                                SetStatus(exception.what(), true);
                            }
                        }
                    }
                    ImGui::EndDragDropTarget();
                }

                ImGui::BeginDisabled(
                    !IsTextureAsset(m_selectedAsset));
                if (ImGui::Button("選択画像をアルベドへ"))
                {
                    try
                    {
                        mesh->SetAlbedoTexturePath(
                            m_selectedAsset);
                        RecordHistory();
                        SetStatus(
                            "アルベド画像を割り当てました");
                    }
                    // 失敗原因の詳細
                    catch (const std::exception& exception)
                    {
                        SetStatus(exception.what(), true);
                    }
                }
                ImGui::EndDisabled();
                if (!mesh->AlbedoTexturePath().empty())
                {
                    ImGui::SameLine();
                    if (ImGui::Button("アルベド解除"))
                    {
                        mesh->SetAlbedoTexturePath({});
                        RecordHistory();
                    }
                }

                // 法線マップのパス
                const auto normalPath =
                    PathToUtf8(mesh->NormalTexturePath());
                ImGui::TextWrapped(
                    "法線マップ: %s",
                    normalPath.empty()
                        ? "（未設定）"
                        : normalPath.c_str());
                if (ImGui::BeginDragDropTarget())
                {
                    // ドロップしたアセット情報
                    if (const ImGuiPayload* payload =
                        ImGui::AcceptDragDropPayload(AssetPayload))
                    {
                        // ドロップしたAnimationまたはControllerのパス
                        const auto droppedPath = PathFromUtf8(
                            static_cast<const char*>(payload->Data));
                        if (!IsTextureAsset(droppedPath))
                        {
                            SetStatus(
                                "画像ファイルをドロップしてください",
                                true);
                        }
                        else
                        {
                            try
                            {
                                mesh->SetNormalTexturePath(
                                    droppedPath);
                                RecordHistory();
                                SetStatus(
                                    "法線マップを割り当てました");
                            }
                            // 失敗原因の詳細
                            catch (const std::exception& exception)
                            {
                                SetStatus(exception.what(), true);
                            }
                        }
                    }
                    ImGui::EndDragDropTarget();
                }

                ImGui::BeginDisabled(
                    !IsTextureAsset(m_selectedAsset));
                if (ImGui::Button("選択画像を法線へ"))
                {
                    try
                    {
                        mesh->SetNormalTexturePath(
                            m_selectedAsset);
                        RecordHistory();
                        SetStatus(
                            "法線マップを割り当てました");
                    }
                    // 失敗原因の詳細
                    catch (const std::exception& exception)
                    {
                        SetStatus(exception.what(), true);
                    }
                }
                ImGui::EndDisabled();
                if (!mesh->NormalTexturePath().empty())
                {
                    ImGui::SameLine();
                    if (ImGui::Button("法線解除"))
                    {
                        mesh->SetNormalTexturePath({});
                        RecordHistory();
                    }
                }

                drawPbrMapSlots(mesh);
            }
            // 現在編集するModel Renderer
            else if (auto* model = dynamic_cast<ModelRendererComponent*>(component.get()))
            {
                // Model Rendererの参照パス
                const auto modelPath = PathToUtf8(model->ModelPath());
                ImGui::TextWrapped(
                    "モデル: %s",
                    modelPath.empty() ? "（未設定）" : modelPath.c_str());

                if (ImGui::BeginDragDropTarget())
                {
                    // ドロップしたアセット情報
                    if (const ImGuiPayload* payload =
                        ImGui::AcceptDragDropPayload(AssetPayload))
                    {
                        // ドロップしたAnimationまたはControllerのパス
                        const std::filesystem::path droppedPath = PathFromUtf8(
                            static_cast<const char*>(payload->Data));
                        if (IsModelAsset(droppedPath))
                        {
                            try
                            {
                                model->SetModelPath(droppedPath);
                                RecordHistory();
                                SetStatus("3Dモデルを割り当てました");
                            }
                            // 失敗原因の詳細
                            catch (const std::exception& exception)
                            {
                                SetStatus(exception.what(), true);
                            }
                        }
                    }
                    ImGui::EndDragDropTarget();
                }

                if (model->AnimationCount() > 0)
                {
                    // Animator Controllerのパス
                    const auto controllerPath =
                        PathToUtf8(
                            model->AnimationControllerPath());
                    ImGui::SeparatorText(
                        "スケルタルアニメーション");
                    ImGui::TextWrapped(
                        "Animator Controller: %s",
                        controllerPath.empty()
                            ? "（未設定）"
                            : controllerPath.c_str());
                    ImGui::Button(
                        "Animator Controllerをドロップ",
                        ImVec2{ -1.0f, 0.0f });
                    if (ImGui::BeginDragDropTarget())
                    {
                        // ドロップしたアセット情報
                        if (const ImGuiPayload* payload =
                                ImGui::AcceptDragDropPayload(
                                    AssetPayload))
                        {
                            // ドロップしたAnimationまたはControllerのパス
                            const auto droppedPath =
                                PathFromUtf8(
                                    static_cast<const char*>(
                                        payload->Data));
                            if (!IsAnimatorControllerAsset(
                                    droppedPath))
                            {
                                SetStatus(
                                    "Animator Controllerをドロップしてください",
                                    true);
                            }
                            else
                            {
                                try
                                {
                                    model->
                                        SetAnimationControllerPath(
                                            droppedPath);
                                    RecordHistory();
                                    SetStatus(
                                        "モデルへAnimator Controllerを割り当てました");
                                }
                                // 失敗原因の詳細
                                catch (const std::exception&
                                    exception)
                                {
                                    SetStatus(
                                        exception.what(),
                                        true);
                                }
                            }
                        }
                        ImGui::EndDragDropTarget();
                    }
                    ImGui::BeginDisabled(
                        !IsAnimatorControllerAsset(
                            m_selectedAsset));
                    if (ImGui::Button(
                            "選択中Controllerを割り当て"))
                    {
                        try
                        {
                            model->SetAnimationControllerPath(
                                m_selectedAsset);
                            RecordHistory();
                            SetStatus(
                                "モデルへAnimator Controllerを割り当てました");
                        }
                        // 失敗原因の詳細
                        catch (const std::exception& exception)
                        {
                            SetStatus(
                                exception.what(),
                                true);
                        }
                    }
                    ImGui::EndDisabled();
                    ImGui::SameLine();
                    ImGui::BeginDisabled(
                        controllerPath.empty());
                    if (ImGui::Button("Controller再読込"))
                    {
                        try
                        {
                            model->ReloadAnimationController();
                            SetStatus(
                                "モデルのAnimator Controllerを再読み込みしました");
                        }
                        // 失敗原因の詳細
                        catch (const std::exception& exception)
                        {
                            SetStatus(
                                exception.what(),
                                true);
                        }
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("解除"))
                    {
                        model->SetAnimationControllerPath({});
                        RecordHistory();
                    }
                    ImGui::EndDisabled();

                    if (!controllerPath.empty())
                    {
                        ImGui::Text(
                            "現在State: %s%s",
                            model->CurrentAnimationState().empty()
                                ? "（初期化待ち）"
                                : model->CurrentAnimationState()
                                    .c_str(),
                            model->IsAnimationTransitioning()
                                ? "（ブレンド中）"
                                : "");
                        // Collider設定またはAnimation Trigger
                        for (const auto& trigger :
                            model->AnimationTriggers())
                        {
                            // 入力欄またはUI要素の表示名
                            const std::string label =
                                trigger + "##ModelAnimatorTrigger";
                            if (ImGui::Button(label.c_str()))
                            {
                                model->SetAnimationTrigger(
                                    trigger);
                            }
                            ImGui::SameLine();
                        }
                        ImGui::NewLine();
                        // ShaderまたはAnimation parameter
                        for (const auto& parameter :
                            model->
                                AnimationFloatParameters())
                        {
                            // 処理対象の値
                            float value =
                                model->AnimationFloat(
                                    parameter.name);
                            // 入力欄またはUI要素の表示名
                            const std::string label =
                                parameter.name
                                + "##ModelAnimatorFloat";
                            if (ImGui::DragFloat(
                                    label.c_str(),
                                    &value,
                                    0.01f))
                            {
                                model->SetAnimationFloat(
                                    parameter.name,
                                    value);
                            }
                        }
                        if (model->
                                PendingAnimationEventCount()
                            > 0)
                        {
                            ImGui::Text(
                                "未処理Animation Event: %zu",
                                model->
                                    PendingAnimationEventCount());
                            if (ImGui::Button(
                                    "次のEventを確認"))
                            {
                                AnimationEventNotification
                                    event;
                                if (model->
                                    PollAnimationEvent(
                                        event))
                                {
                                    SetStatus(
                                        "Animation Event ["
                                        + event.state
                                        + "] "
                                        + event.name
                                        + (event.payload.empty()
                                            ? std::string{}
                                            : " / "
                                                + event.payload));
                                }
                            }
                        }
                    }

                    ImGui::SeparatorText("Root Motion");
                    // Root Motionを適用するか
                    bool applyRootMotion =
                        model->ApplyRootMotion();
                    if (ImGui::Checkbox(
                            "Root Motionを適用",
                            &applyRootMotion))
                    {
                        model->SetApplyRootMotion(
                            applyRootMotion);
                        RecordHistory();
                    }
                    // 選択中のRoot Motionノード
                    const std::string rootMotionPreview =
                        model->RootMotionNode().empty()
                        ? "自動（最上位ノード）"
                        : model->RootMotionNode();
                    if (ImGui::BeginCombo(
                            "Root Motionノード",
                            rootMotionPreview.c_str()))
                    {
                        if (ImGui::Selectable(
                                "自動（最上位ノード）",
                                model->RootMotionNode()
                                    .empty()))
                        {
                            model->SetRootMotionNode({});
                            RecordHistory();
                        }
                        // Skeletonのノード名候補
                        for (const auto& nodeName :
                            model->SkeletonNodeNames())
                        {
                            if (ImGui::Selectable(
                                    nodeName.c_str(),
                                    nodeName
                                        == model->
                                            RootMotionNode()))
                            {
                                model->SetRootMotionNode(
                                    nodeName);
                                RecordHistory();
                            }
                        }
                        ImGui::EndCombo();
                    }
                    ImGui::TextDisabled(
                        "Play中にルート移動とY回転をGameObjectへ反映します。");

                    // Model所有オブジェクトの識別子
                    const auto modelObjectId =
                        model->Owner().Id();
                    // Editorプレビューを進めるか
                    const bool editorPreviewing =
                        !m_playing
                        && m_modelAnimationPreviewObjectId
                            == modelObjectId;
                    if (editorPreviewing)
                    {
                        model->AdvanceAnimation(
                            ImGui::GetIO().DeltaTime,
                            false);
                    }
                    // 現在選択中のクリップ名
                    const std::string currentClip(
                        model->AnimationName(
                            model->AnimationIndex()));
                    ImGui::BeginDisabled(
                        !controllerPath.empty());
                    if (ImGui::BeginCombo(
                            "アニメーションクリップ",
                            currentClip.c_str()))
                    {
                        // 現在処理する項目の添字
                        for (std::size_t index = 0;
                            index < model->AnimationCount();
                            ++index)
                        {
                            // 現在の選択クリップか
                            const bool clipSelected =
                                index
                                == model->AnimationIndex();
                            // アニメーションクリップ名
                            const std::string name(
                                model->AnimationName(index));
                            if (ImGui::Selectable(
                                    name.c_str(),
                                    clipSelected))
                            {
                                model->SetAnimationIndex(index);
                                RecordHistory();
                            }
                            if (clipSelected)
                            {
                                ImGui::SetItemDefaultFocus();
                            }
                        }
                        ImGui::EndCombo();
                    }
                    ImGui::EndDisabled();

                    // Animation再生中か
                    const bool animationUiPlaying =
                        m_playing
                            ? model->IsAnimationPlaying()
                            : editorPreviewing;
                    if (animationUiPlaying)
                    {
                        if (ImGui::Button(
                                "アニメーション一時停止"))
                        {
                            model->PauseAnimation();
                            if (!m_playing)
                            {
                                m_modelAnimationPreviewObjectId =
                                    {};
                            }
                        }
                    }
                    else if (ImGui::Button(
                        "アニメーション再生"))
                    {
                        if (!m_playing)
                        {
                            m_modelAnimationPreviewObjectId =
                                modelObjectId;
                        }
                        model->PlayAnimation();
                    }
                    ImGui::SameLine();
                    if (ImGui::Button(
                            "アニメーション停止"))
                    {
                        model->StopAnimation();
                        if (!m_playing)
                        {
                            m_modelAnimationPreviewObjectId =
                                {};
                        }
                    }

                    // アニメーションの再生時刻
                    float animationTime =
                        model->AnimationTime();
                    if (ImGui::SliderFloat(
                            "再生位置",
                            &animationTime,
                            0.0f,
                            model->AnimationDuration(),
                            "%.2f 秒"))
                    {
                        model->SetAnimationTime(
                            animationTime);
                    }
                    // Animationの再生速度
                    float animationSpeed =
                        model->AnimationSpeed();
                    if (ImGui::DragFloat(
                            "再生速度",
                            &animationSpeed,
                            0.05f,
                            -8.0f,
                            8.0f,
                            "%.2fx"))
                    {
                        model->SetAnimationSpeed(
                            animationSpeed);
                        RecordHistory();
                    }
                    // Animationを繰り返すか
                    bool animationLoop =
                        model->AnimationLoop();
                    if (ImGui::Checkbox(
                            "ループ再生",
                            &animationLoop))
                    {
                        model->SetAnimationLoop(
                            animationLoop);
                        RecordHistory();
                    }
                    // 起動時に自動再生するか
                    bool playOnStart =
                        model->AnimationPlayOnStart();
                    if (ImGui::Checkbox(
                            "ゲーム開始時に再生",
                            &playOnStart))
                    {
                        model->SetAnimationPlayOnStart(
                            playOnStart);
                        RecordHistory();
                    }
                }

                // 共有Materialの参照パス
                const auto materialPath =
                    model->MaterialAssetPath();
                // Material参照の表示名
                const auto materialLabel =
                    PathToUtf8(materialPath);
                ImGui::TextWrapped(
                    "Material: %s",
                    materialLabel.empty()
                        ? "（個別設定）"
                        : materialLabel.c_str());
                if (ImGui::BeginDragDropTarget())
                {
                    // ドロップしたアセット情報
                    if (const ImGuiPayload* payload =
                        ImGui::AcceptDragDropPayload(AssetPayload))
                    {
                        // ドロップしたAnimationまたはControllerのパス
                        const auto droppedPath = PathFromUtf8(
                            static_cast<const char*>(
                                payload->Data));
                        if (IsMaterialAsset(droppedPath))
                        {
                            try
                            {
                                model->SetMaterialAssetPath(
                                    droppedPath);
                                RecordHistory();
                                SetStatus(
                                    "Lit Materialを割り当てました");
                            }
                            // 失敗原因の詳細
                            catch (const std::exception& exception)
                            {
                                SetStatus(exception.what(), true);
                            }
                        }
                        else
                        {
                            SetStatus(
                                "Materialアセットをドロップしてください",
                                true);
                        }
                    }
                    ImGui::EndDragDropTarget();
                }

                ImGui::BeginDisabled(
                    !IsMaterialAsset(m_selectedAsset));
                if (ImGui::Button(
                    "選択Materialをモデルへ"))
                {
                    try
                    {
                        model->SetMaterialAssetPath(
                            m_selectedAsset);
                        RecordHistory();
                        SetStatus(
                            "Lit Materialを割り当てました");
                    }
                    // 失敗原因の詳細
                    catch (const std::exception& exception)
                    {
                        SetStatus(exception.what(), true);
                    }
                }
                ImGui::EndDisabled();
                if (!materialPath.empty())
                {
                    if (ImGui::Button(
                        "モデルMaterialへ保存"))
                    {
                        try
                        {
                            SaveLitMaterialAsset(
                                m_graphics.Assets().ResolvePath(
                                    materialPath),
                                model->Material(),
                                &m_graphics.Assets().
                                    Database());
                            ReloadSharedMaterial(materialPath);
                            SetStatus(
                                "共有Materialを保存しました: "
                                + materialLabel);
                        }
                        // 失敗原因の詳細
                        catch (const std::exception& exception)
                        {
                            SetStatus(exception.what(), true);
                        }
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("モデル再読込"))
                    {
                        try
                        {
                            model->ReloadMaterialAsset();
                            RecordHistory();
                            SetStatus(
                                "Materialを再読み込みしました");
                        }
                        // 失敗原因の詳細
                        catch (const std::exception& exception)
                        {
                            SetStatus(exception.what(), true);
                        }
                    }
                    if (ImGui::Button("モデルMaterialを個別化"))
                    {
                        model->SetMaterialAssetPath({});
                        RecordHistory();
                        SetStatus(
                            "Material参照を解除し、現在値を保持しました");
                    }
                    ImGui::TextDisabled(
                        "保存すると同じMaterialを使う全オブジェクトへ反映されます。");
                }

                // ワイヤーフレーム描画を使うか
                bool wireframe = model->IsWireframe();
                if (ImGui::Checkbox("ワイヤーフレーム", &wireframe))
                {
                    model->SetWireframe(wireframe);
                    RecordHistory();
                }

                // 個別材質の上書きを使うか
                bool materialOverride =
                    model->IsMaterialOverrideEnabled();
                if (ImGui::Checkbox(
                    "マテリアルを上書き",
                    &materialOverride))
                {
                    try
                    {
                        model->SetMaterialOverrideEnabled(
                            materialOverride);
                        RecordHistory();
                    }
                    // 失敗原因の詳細
                    catch (const std::exception& exception)
                    {
                        SetStatus(exception.what(), true);
                    }
                }

                // 従来のDirectXTK描画を使うか
                bool legacyShading =
                    model->UsesLegacyShading();
                if (ImGui::Checkbox(
                    "従来のDirectXTK描画を使う",
                    &legacyShading))
                {
                    try
                    {
                        model->SetUseLegacyShading(
                            legacyShading);
                        RecordHistory();
                    }
                    // 失敗原因の詳細
                    catch (const std::exception& exception)
                    {
                        SetStatus(exception.what(), true);
                    }
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "オフ（既定）はLamaPon LitのPBRで描き、"
                        "法線マップ・metallicが効きます。"
                        "旧バージョンと同じ見た目に戻したいときだけ"
                        "オンにしてください");
                }

                // モデル内蔵色を保つか
                bool preserveEmbeddedColor =
                    model->PreserveEmbeddedMaterialColor();
                if (ImGui::Checkbox(
                    "モデル内の色を保持",
                    &preserveEmbeddedColor))
                {
                    model->SetPreserveEmbeddedMaterialColor(
                        preserveEmbeddedColor);
                    RecordHistory();
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "CMO/SDKMESH内のDiffuseColorへ上書き色を掛けます");
                }

                // 上書きの有無に関係なく実際の描画経路を出します（Litか従来のDirectXTKかが分かるように）。
                if (model->UsesLamaPonLit())
                {
                    // モデルの描画経路
                    const auto status =
                        model->CommonLitStatus();
                    ImGui::TextDisabled(
                        "描画経路: %.*s",
                        static_cast<int>(status.size()),
                        status.data());
                }
                else
                {
                    ImGui::TextDisabled(
                        "描画経路: DirectXTK内蔵マテリアル");
                }

                if (model->IsMaterialOverrideEnabled())
                {
                    // 編集中の色
                    auto color = model->Color();
                    if (ImGui::ColorEdit3(
                        "ベースカラー",
                        &color.x))
                    {
                        model->SetColor(color);
                    }
                    if (ImGui::IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }

                    // 材質の粗さ
                    float roughness = model->Roughness();
                    if (ImGui::SliderFloat(
                        "ラフネス",
                        &roughness,
                        0.02f,
                        1.0f,
                        "%.2f"))
                    {
                        model->SetRoughness(roughness);
                    }
                    if (ImGui::IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }

                    // Modelの金属度
                    float modelMetallic =
                        model->Metallic();
                    if (ImGui::SliderFloat(
                        "メタリック##Model",
                        &modelMetallic,
                        0.0f,
                        1.0f,
                        "%.2f"))
                    {
                        model->SetMetallic(modelMetallic);
                    }
                    if (ImGui::IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }

                    // 法線マップの強さ
                    float normalStrength =
                        model->NormalStrength();
                    if (ImGui::SliderFloat(
                        "モデル法線強度",
                        &normalStrength,
                        0.0f,
                        2.0f,
                        "%.2f"))
                    {
                        model->SetNormalStrength(
                            normalStrength);
                    }
                    if (ImGui::IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }

                    // 設定するShaderのパス
                    auto shaderSelection =
                        model->ShaderPath();
                    if (DrawShaderAssetSelector(
                            "Shaderを選択##ModelRenderer",
                            shaderSelection,
                            true))
                    {
                        model->SetShaderPath(
                            shaderSelection);
                        ApplyShaderPropertyDefaults(
                            shaderSelection,
                            [model](
                                const std::size_t index,
                                const DirectX::XMFLOAT4& value)
                            {
                                model->SetCustomParameter(
                                    index,
                                    value);
                            });
                        RecordHistory();
                        SetStatus(
                            shaderSelection.empty()
                                ? "標準Lit Shaderへ戻しました"
                                : "モデルへカスタムShaderを設定しました");
                    }
                    // 現在のShaderパス
                    const auto shaderPath =
                        PathToUtf8(model->ShaderPath());
                    ImGui::TextWrapped(
                        "Shader: %s",
                        shaderPath.empty()
                            ? "（LamaPon Lit）"
                            : shaderPath.c_str());
                    if (ImGui::BeginDragDropTarget())
                    {
                        // ドロップしたアセット情報
                        if (const ImGuiPayload* payload =
                            ImGui::AcceptDragDropPayload(AssetPayload))
                        {
                            // ドロップしたAnimationまたはControllerのパス
                            const auto droppedPath = PathFromUtf8(
                                static_cast<const char*>(payload->Data));
                            // Shader割当てのエラー
                            std::string assignmentError;
                            if (IsAssignableMaterialShaderAsset(
                                    m_graphics.Assets(),
                                    droppedPath,
                                    &assignmentError))
                            {
                                if (IsAssetSelectionChange(
                                        model->ShaderPath(),
                                        droppedPath))
                                {
                                    model->SetShaderPath(droppedPath);
                                    ApplyShaderPropertyDefaults(
                                        droppedPath,
                                        [model](
                                            const std::size_t index,
                                            const DirectX::XMFLOAT4& value)
                                        {
                                            model->SetCustomParameter(
                                                index,
                                                value);
                                        });
                                    RecordHistory();
                                    SetStatus(
                                        "モデルへカスタムShaderを設定しました");
                                }
                            }
                            else
                            {
                                SetStatus(
                                    IsShaderErrorPlaceholder(
                                        droppedPath)
                                        ? "このShaderはエンジンが"
                                          "「壊れている印」に使うため、"
                                          "割り当てられません"
                                        : (!assignmentError.empty()
                                            ? assignmentError
                                            : "HLSLまたはtypeがmaterialの"
                                              "Shader Manifestをドロップして"
                                              "ください"),
                                    true);
                            }
                        }
                        ImGui::EndDragDropTarget();
                    }
                    // 選択Shaderの検証エラー
                    std::string selectedShaderError;
                    // 選択Shaderを割当て可能か
                    const bool selectedShaderAssignable =
                        IsAssignableMaterialShaderAsset(
                            m_graphics.Assets(),
                            m_selectedAsset,
                            &selectedShaderError);
                    // 選択Shaderが変更対象か
                    const bool selectedShaderChanges =
                        selectedShaderAssignable
                        && IsAssetSelectionChange(
                            model->ShaderPath(),
                            m_selectedAsset);
                    ImGui::BeginDisabled(!selectedShaderChanges);
                    if (ImGui::Button("選択Shaderをモデルへ"))
                    {
                        model->SetShaderPath(m_selectedAsset);
                        ApplyShaderPropertyDefaults(
                            m_selectedAsset,
                            [model](
                                const std::size_t index,
                                const DirectX::XMFLOAT4& value)
                            {
                                model->SetCustomParameter(index, value);
                            });
                        RecordHistory();
                    }
                    // 押せない理由を出します。
                    // 灰色のまま黙っていると「壊れている」と読まれます。
                    if (IsShaderErrorPlaceholder(m_selectedAsset))
                    {
                        showItemTooltip(
                            "このShaderはエンジンが「壊れている印」に"
                            "使うため、割り当てられません");
                    }
                    else if (IsShaderManifestAsset(m_selectedAsset)
                        && !selectedShaderError.empty())
                    {
                        showItemTooltip(selectedShaderError.c_str());
                    }
                    else if (selectedShaderAssignable
                        && !selectedShaderChanges)
                    {
                        showItemTooltip(
                            "このShaderは既に設定されています");
                    }
                    ImGui::EndDisabled();
                    if (!model->ShaderPath().empty())
                    {
                        if (ImGui::Button("モデルShader再コンパイル"))
                        {
                            model->ReloadShader();
                            SetStatus(
                                model->ShaderError().empty()
                                    ? "Shaderを再コンパイルしました"
                                    : model->ShaderError(),
                                !model->ShaderError().empty());
                        }
                        ImGui::SameLine();
                        if (ImGui::Button("モデルを標準Litへ"))
                        {
                            model->SetShaderPath({});
                            RecordHistory();
                        }
                    }
                    if (!model->ShaderError().empty())
                    {
                        DrawShaderError(
                            model->ShaderPath(),
                            model->ShaderError(),
                            "ModelShaderError");
                    }
                    if (m_graphics.IsShaderCompiling(
                            model->ShaderPath(),
                            model->ShaderKeywords()))
                    {
                        ImGui::TextColored(
                            ImVec4{ 0.55f, 0.80f, 1.0f, 1.0f },
                            "Shaderをコンパイル中… "
                            "（出来るまで標準Litで描いています）");
                    }
                    if (DrawShaderKeywordToggles(
                            model->ShaderPath(),
                            "ModelShaderKeywords",
                            model->ShaderKeywords(),
                            [model](
                                ShaderKeywordSet keywords)
                            {
                                model->SetShaderKeywords(
                                    std::move(keywords));
                            }))
                    {
                        RecordHistory();
                    }
                    if (ImGui::TreeNode(
                        "モデルShaderパラメーター"))
                    {
                        // 公開プロパティの編集結果
                        const auto edit = DrawCustomShaderParameters(
                            model->ShaderPath(),
                            "ModelShaderParameters",
                            [model](
                                const std::size_t index)
                            {
                                return model
                                    ->CustomParameter(index);
                            },
                            [model](
                                const std::size_t index,
                                const DirectX::XMFLOAT4& value)
                            {
                                model->SetCustomParameter(
                                    index,
                                    value);
                            },
                            [model](
                                const std::size_t index)
                            {
                                return model->Material()
                                    .CustomTexture(index);
                            },
                            [model](
                                const std::size_t index,
                                std::filesystem::path path)
                            {
                                model->SetCustomTexturePath(
                                    index,
                                    std::move(path));
                            });
                        if (edit.committed)
                        {
                            RecordHistory();
                        }
                        ImGui::TreePop();
                    }

                    // アルベドテクスチャのパス
                    const auto albedoPath =
                        PathToUtf8(
                            model->AlbedoTexturePath());
                    ImGui::TextWrapped(
                        "アルベド: %s",
                        albedoPath.empty()
                            ? model->UsesCommonLit()
                                ? "（白テクスチャ）"
                                : "（モデル内蔵を使用）"
                            : albedoPath.c_str());
                    if (ImGui::BeginDragDropTarget())
                    {
                        // ドロップしたアセット情報
                        if (const ImGuiPayload* payload =
                            ImGui::AcceptDragDropPayload(
                                AssetPayload))
                        {
                            // ドロップしたAnimationまたはControllerのパス
                            const auto droppedPath =
                                PathFromUtf8(
                                    static_cast<const char*>(
                                        payload->Data));
                            if (IsTextureAsset(droppedPath))
                            {
                                try
                                {
                                    model->SetAlbedoTexturePath(
                                        droppedPath);
                                    RecordHistory();
                                    SetStatus(
                                        "モデルのアルベド画像を割り当てました");
                                }
                                // 失敗原因の詳細
                                catch (const std::exception& exception)
                                {
                                    SetStatus(
                                        exception.what(),
                                        true);
                                }
                            }
                        }
                        ImGui::EndDragDropTarget();
                    }

                    ImGui::BeginDisabled(
                        !IsTextureAsset(m_selectedAsset));
                    if (ImGui::Button(
                        "選択画像をモデルのアルベドへ"))
                    {
                        try
                        {
                            model->SetAlbedoTexturePath(
                                m_selectedAsset);
                            RecordHistory();
                            SetStatus(
                                "モデルのアルベド画像を割り当てました");
                        }
                        // 失敗原因の詳細
                        catch (const std::exception& exception)
                        {
                            SetStatus(exception.what(), true);
                        }
                    }
                    ImGui::EndDisabled();
                    if (!model->AlbedoTexturePath().empty())
                    {
                        ImGui::SameLine();
                        if (ImGui::Button("モデルアルベド解除"))
                        {
                            try
                            {
                                model->SetAlbedoTexturePath({});
                                RecordHistory();
                            }
                            // 失敗原因の詳細
                            catch (const std::exception& exception)
                            {
                                SetStatus(exception.what(), true);
                            }
                        }
                    }

                    // 法線マップのパス
                    const auto normalPath =
                        PathToUtf8(
                            model->NormalTexturePath());
                    ImGui::TextWrapped(
                        "法線マップ: %s",
                        normalPath.empty()
                            ? model->UsesCommonLit()
                                ? "（フラット法線）"
                                : "（モデル内蔵を使用）"
                            : normalPath.c_str());
                    if (ImGui::IsItemHovered())
                    {
                        ImGui::SetTooltip(
                            model->UsesCommonLit()
                                ? "LamaPon Litの法線マッピングを使用します"
                                : "DirectXTKのNormalMapEffectを使うモデルで有効です");
                    }
                    if (ImGui::BeginDragDropTarget())
                    {
                        // ドロップしたアセット情報
                        if (const ImGuiPayload* payload =
                            ImGui::AcceptDragDropPayload(
                                AssetPayload))
                        {
                            // ドロップしたAnimationまたはControllerのパス
                            const auto droppedPath =
                                PathFromUtf8(
                                    static_cast<const char*>(
                                        payload->Data));
                            if (IsTextureAsset(droppedPath))
                            {
                                try
                                {
                                    model->SetNormalTexturePath(
                                        droppedPath);
                                    RecordHistory();
                                    SetStatus(
                                        "モデルの法線マップを割り当てました");
                                }
                                // 失敗原因の詳細
                                catch (const std::exception& exception)
                                {
                                    SetStatus(
                                        exception.what(),
                                        true);
                                }
                            }
                        }
                        ImGui::EndDragDropTarget();
                    }

                    ImGui::BeginDisabled(
                        !IsTextureAsset(m_selectedAsset));
                    if (ImGui::Button(
                        "選択画像をモデルの法線へ"))
                    {
                        try
                        {
                            model->SetNormalTexturePath(
                                m_selectedAsset);
                            RecordHistory();
                            SetStatus(
                                "モデルの法線マップを割り当てました");
                        }
                        // 失敗原因の詳細
                        catch (const std::exception& exception)
                        {
                            SetStatus(exception.what(), true);
                        }
                    }
                    ImGui::EndDisabled();
                    if (!model->NormalTexturePath().empty())
                    {
                        ImGui::SameLine();
                        if (ImGui::Button("モデル法線解除"))
                        {
                            try
                            {
                                model->SetNormalTexturePath({});
                                RecordHistory();
                            }
                            // 失敗原因の詳細
                            catch (const std::exception& exception)
                            {
                                SetStatus(exception.what(), true);
                            }
                        }
                    }
                }

                drawPbrMapSlots(model);

                if (!modelPath.empty() && ImGui::Button("モデルを解除"))
                {
                    model->SetModelPath({});
                    RecordHistory();
                    SetStatus("3Dモデルを解除しました");
                }
            }
            // 現在編集するSprite Renderer
            else if (auto* sprite = dynamic_cast<SpriteRendererComponent*>(component.get()))
            {
                // Render Texture欄の編集結果
                const auto pickedRenderTexture =
                    DrawRenderTexturePicker(
                        "SpriteRenderTexture",
                        sprite->RenderTexture());
                if (pickedRenderTexture.value.has_value())
                {
                    sprite->SetRenderTexture(
                        *pickedRenderTexture.value);
                }
                if (pickedRenderTexture.commit)
                {
                    RecordHistory();
                }

                // Colliderまたは描画サイズ
                auto size = sprite->Size();
                if (ImGui::DragFloat2("サイズ", &size.x, 0.01f))
                {
                    sprite->SetSize(size);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 編集中の色
                auto color = sprite->Color();
                if (ImGui::ColorEdit4("色", &color.x))
                {
                    sprite->SetColor(color);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // Spriteの回転基準点
                auto pivot = sprite->Pivot();
                if (ImGui::DragFloat2("基準点", &pivot.x, 0.01f))
                {
                    sprite->SetPivot(pivot);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                if (selected->GetComponent<
                        UIRectTransformComponent>()
                    != nullptr)
                {
                    ImGui::TextDisabled(
                        "UI Rect Transformがあるので使われません"
                        "（位置はRect Transform、回転は矩形の中心）");
                }
                else
                {
                    ImGui::TextDisabled(
                        "0,0で左上、0.5,0.5で中心。位置が指す点と"
                        "回転の中心になります");
                }

                // SpriteまたはTilemapの描画順
                auto sortOrder = sprite->SortOrder();
                if (ImGui::DragInt("描画順", &sortOrder))
                {
                    sprite->SetSortOrder(sortOrder);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                ImGui::TextDisabled(
                    "数値が大きいほど手前に表示されます");

                // Sprite Maskとの合成方法
                const char* maskInteractionNames[]{
                    "なし",
                    "マスクの内側だけ表示",
                    "マスクの外側だけ表示"
                };
                // 選択中のMask合成方法
                int selectedMaskInteraction =
                    static_cast<int>(
                        sprite->MaskInteraction());
                if (ImGui::Combo(
                        "Sprite Mask",
                        &selectedMaskInteraction,
                        maskInteractionNames,
                        static_cast<int>(
                            std::size(
                                maskInteractionNames))))
                {
                    sprite->SetMaskInteraction(
                        static_cast<
                            SpriteMaskInteraction>(
                                selectedMaskInteraction));
                    RecordHistory();
                }

                // 正規化ソース矩形（0～1）。
                // Sprite画像の切り出し領域
                auto sourceRect = sprite->SourceRect();
                if (ImGui::DragFloat4(
                        "切り出し矩形 (U, V, 幅, 高さ / 0～1)",
                        &sourceRect.x, 0.01f))
                {
                    sprite->SetSourceRect(sourceRect);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                ImGui::TextDisabled(
                    "{0,0,1,1}で画像全体を表示します");
                // 画像全体以外を切り出すか
                const bool hasSourceRect =
                    sourceRect.x != 0.0f
                    || sourceRect.y != 0.0f
                    || sourceRect.z != 1.0f
                    || sourceRect.w != 1.0f;
                if (hasSourceRect
                    && ImGui::Button("切り出し矩形を解除"))
                {
                    sprite->SetSourceRect(
                        { 0.0f, 0.0f, 1.0f, 1.0f });
                    RecordHistory();
                }

                // メッシュ分割の列数と行数
                int meshGrid[2]{
                    sprite->MeshColumns(),
                    sprite->MeshRows() };
                if (ImGui::DragInt2(
                        "メッシュ分割（列×行）",
                        meshGrid))
                {
                    sprite->SetMeshGrid(
                        meshGrid[0],
                        meshGrid[1]);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                ImGui::TextDisabled(
                    "1×1は通常の矩形です。分割すると格子状の"
                    "メッシュで描き、ボーンやパラメータで"
                    "絵を曲げられるようになります（1〜64）");

                // Sprite Shaderのパス
                auto spriteShader = sprite->ShaderPath();
                if (DrawShaderAssetSelector(
                        "UIシェーダー##SpriteRenderer",
                        spriteShader))
                {
                    sprite->SetShaderPath(spriteShader);
                    ApplyShaderPropertyDefaults(
                        spriteShader,
                        [sprite](
                            const std::size_t index,
                            const DirectX::XMFLOAT4& value)
                        {
                            sprite->SetCustomParameter(index, value);
                        });
                    RecordHistory();
                }
                // Sprite Shaderの表示パス
                const auto spriteShaderPath =
                    PathToUtf8(sprite->ShaderPath());
                ImGui::TextWrapped(
                    "UI Shader: %s",
                    spriteShaderPath.empty()
                        ? "標準 Sprite"
                        : spriteShaderPath.c_str());
                if (!sprite->ShaderPath().empty())
                {
                    if (ImGui::Button(
                            "UIシェーダーを再コンパイル"))
                    {
                        sprite->ReloadShader();
                    }
                    ImGui::SameLine();
                    if (ImGui::Button(
                            "標準Spriteへ戻す"))
                    {
                        sprite->SetShaderPath({});
                        RecordHistory();
                    }
                }
                if (!sprite->ShaderError().empty())
                {
                    DrawShaderError(
                        sprite->ShaderPath(),
                        sprite->ShaderError(),
                        "SpriteShaderError");
                }
                if (ImGui::TreeNode(
                        "UIシェーダーパラメーター"))
                {
                    // 現在処理する項目の添字
                    for (std::size_t index = 0;
                        index
                            < SpriteRendererComponent::
                                CustomParameterCount;
                        ++index)
                    {
                        // ShaderまたはAnimation parameter
                        auto parameter =
                            sprite->CustomParameter(index);
                        // 入力欄またはUI要素の表示名
                        const std::string label =
                            "Parameter "
                            + std::to_string(index + 1)
                            + "##SpriteShaderParameter"
                            + std::to_string(index);
                        if (ImGui::DragFloat4(
                                label.c_str(),
                                &parameter.x,
                                0.01f))
                        {
                            sprite->SetCustomParameter(
                                index,
                                parameter);
                        }
                        if (ImGui::
                            IsItemDeactivatedAfterEdit())
                        {
                            RecordHistory();
                        }
                    }
                    ImGui::TreePop();
                }

                // テクスチャの参照パス
                const auto texturePath = PathToUtf8(sprite->TexturePath());
                ImGui::TextWrapped(
                    "テクスチャ: %s",
                    texturePath.empty() ? "（白）" : texturePath.c_str());

                // 内蔵テクスチャ候補
                const char* builtInTextureNames[] = {
                    "Custom / current",
                    "builtin/circle",
                    "builtin/triangle",
                    "builtin/ring"
                };
                // 選択中の内蔵テクスチャ
                int builtInTexture = 0;
                // 比較用の正規化済みパス
                auto normalizedTexturePath =
                    Lowercase(texturePath);
                std::ranges::replace(
                    normalizedTexturePath,
                    '\\',
                    '/');
                // 現在処理する項目の添字
                for (int index = 1;
                    index < static_cast<int>(
                        std::size(builtInTextureNames));
                    ++index)
                {
                    if (normalizedTexturePath
                        == builtInTextureNames[index])
                    {
                        builtInTexture = index;
                        break;
                    }
                }
                if (ImGui::Combo(
                        "Built-in Texture##SpriteRenderer",
                        &builtInTexture,
                        builtInTextureNames,
                        static_cast<int>(
                            std::size(builtInTextureNames)))
                    && builtInTexture > 0)
                {
                    sprite->SetTexturePath(
                        PathFromUtf8(
                            builtInTextureNames[builtInTexture]));
                    RecordHistory();
                }

                if (ImGui::BeginDragDropTarget())
                {
                    // ドロップしたアセット情報
                    if (const ImGuiPayload* payload =
                        ImGui::AcceptDragDropPayload(AssetPayload))
                    {
                        // ドロップしたAnimationまたはControllerのパス
                        const auto droppedPath = PathFromUtf8(
                            static_cast<const char*>(payload->Data));
                        if (!IsTextureAsset(droppedPath))
                        {
                            SetStatus(
                                "画像ファイルをドロップしてください",
                                true);
                        }
                        else
                        {
                            try
                            {
                                sprite->SetTexturePath(droppedPath);
                                RecordHistory();
                                SetStatus("スプライト画像を割り当てました");
                            }
                            // 失敗原因の詳細
                            catch (const std::exception& exception)
                            {
                                SetStatus(exception.what(), true);
                            }
                        }
                    }
                    ImGui::EndDragDropTarget();
                }

                if (!texturePath.empty() && ImGui::Button("画像を解除"))
                {
                    sprite->SetTexturePath({});
                    RecordHistory();
                    SetStatus("スプライト画像を解除しました");
                }
            }
            // 現在編集するSprite Mask
            else if (auto* spriteMask =
                dynamic_cast<SpriteMaskComponent*>(
                    component.get()))
            {
                // Sprite Mask形状の候補
                const char* maskShapeNames[]{
                    "矩形",
                    "円"
                };
                // 選択中のMask形状
                int selectedMaskShape =
                    static_cast<int>(spriteMask->Shape());
                if (ImGui::Combo(
                        "形状##SpriteMask",
                        &selectedMaskShape,
                        maskShapeNames,
                        static_cast<int>(
                            std::size(maskShapeNames))))
                {
                    spriteMask->SetShape(
                        static_cast<SpriteMaskShape>(
                            selectedMaskShape));
                    RecordHistory();
                }

                // Sprite Maskの大きさ
                auto maskSize = spriteMask->Size();
                if (ImGui::DragFloat2(
                        spriteMask->Shape()
                                == SpriteMaskShape::Circle
                            ? "直径##SpriteMask"
                            : "サイズ##SpriteMask",
                        &maskSize.x, 0.01f))
                {
                    spriteMask->SetSize(maskSize);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                ImGui::TextDisabled(
                    "円の場合は幅の値だけを直径として使います。"
                    "MaskInteractionをVisibleInsideMask／"
                    "VisibleOutsideMaskに設定したSprite Renderer"
                    "だけがこのマスクの影響を受けます。");
            }
            // 現在編集するReflection Probe
            else if (auto* reflectionProbe =
                dynamic_cast<ReflectionProbeComponent*>(
                    component.get()))
            {
                // Probeの影響範囲
                float probeRange =
                    reflectionProbe->Range();
                if (ImGui::DragFloat(
                        "影響範囲",
                        &probeRange,
                        0.25f,
                        0.1f,
                        10000.0f,
                        "%.1f"))
                {
                    reflectionProbe->SetRange(probeRange);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                showItemTooltip(
                    "中心がこの半径に入っているオブジェクトの反射が"
                    "このプローブの結果へ置き換わります。");

                // Probeの反射強度
                float probeIntensity =
                    reflectionProbe->Intensity();
                if (ImGui::DragFloat(
                        "強さ",
                        &probeIntensity,
                        0.05f,
                        0.0f,
                        10.0f,
                        "%.2f"))
                {
                    reflectionProbe->SetIntensity(
                        probeIntensity);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // Probeのボックス射影範囲
                auto boxExtents =
                    reflectionProbe->BoxExtents();
                if (ImGui::DragFloat3(
                        "箱の大きさ（半径）",
                        &boxExtents.x,
                        0.1f,
                        0.0f,
                        10000.0f,
                        "%.2f"))
                {
                    reflectionProbe->SetBoxExtents(
                        boxExtents);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                showItemTooltip(
                    "部屋の大きさを入れると、壁・床・天井が正しい"
                    "距離で映ります（ボックス射影）。0のままだと"
                    "映り込みが無限遠にあるように見え、カメラを"
                    "動かしても動きません。屋外や空を映すなら0で"
                    "構いません。");
                if (!reflectionProbe->UsesBoxProjection())
                {
                    ImGui::TextDisabled(
                        "ボックス射影は無効（3軸すべてに"
                        "正の値が必要）");
                }

                // Probe間で反射を混ぜる距離
                float blendDistance =
                    reflectionProbe->BlendDistance();
                if (ImGui::DragFloat(
                        "混ぜ始める距離",
                        &blendDistance,
                        0.1f,
                        0.0f,
                        10000.0f,
                        "%.2f"))
                {
                    reflectionProbe->SetBlendDistance(
                        blendDistance);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                showItemTooltip(
                    "隣のプローブと混ぜ始める距離です（影響範囲の"
                    "内側から測った厚み）。0のままだと境界をまたいだ"
                    "瞬間に映り込みが切り替わります。値を入れると"
                    "少しずつ移るので、部屋をまたぐときの飛びが"
                    "無くなります。");

                if (ImGui::Button("ベイクし直す"))
                {
                    reflectionProbe->RequestBake();
                }
                showItemTooltip(
                    "この位置から見たシーンを撮り直します。物を"
                    "動かした後に押してください。");
                ImGui::SameLine();
                ImGui::TextDisabled(
                    reflectionProbe->IsBakeRequested()
                        ? "ベイク待ち"
                        : (reflectionProbe->IsBaked()
                            ? "ベイク済み"
                            : "未ベイク"));
                ImGui::TextDisabled(
                    "シーン読み込み時に自動でベイクされます。"
                    "結果はファイルへは保存されません。");
            }
            // 現在編集する描画カリング
            else if (auto* renderCulling =
                dynamic_cast<RenderCullingComponent*>(
                    component.get()))
            {
                // 常時描画する設定
                bool alwaysVisible =
                    renderCulling->AlwaysVisible();
                if (ImGui::Checkbox(
                        "カメラ外でも描画",
                        &alwaysVisible))
                {
                    renderCulling->SetAlwaysVisible(
                        alwaysVisible);
                    RecordHistory();
                }
                showItemTooltip(
                    "視錐台・遮蔽カリングの対象から外し、常に描画します。"
                    "広い地形や背景向けの設定です。");

                // 視錐台カリングの余白
                float cullingMargin =
                    renderCulling->CullingMargin();
                ImGui::BeginDisabled(alwaysVisible);
                if (ImGui::DragFloat(
                        "カリング余白",
                        &cullingMargin,
                        0.25f,
                        0.0f,
                        100000.0f,
                        "%.2f"))
                {
                    renderCulling->SetCullingMargin(
                        cullingMargin);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                ImGui::EndDisabled();
                showItemTooltip(
                    "視錐台カリングの境界をワールド単位で広げます。"
                    "0 は追加の余白なしです。");
            }
            // 現在編集するSprite Animator
            else if (auto* spriteAnimator =
                dynamic_cast<SpriteAnimatorComponent*>(
                    component.get()))
            {
                // スプライトシートの分割数
                int grid[2]{
                    spriteAnimator->Columns(),
                    spriteAnimator->Rows() };
                if (ImGui::DragInt2(
                        "シート分割（列×行）",
                        grid))
                {
                    spriteAnimator->SetSheetGrid(
                        grid[0],
                        grid[1]);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                ImGui::TextDisabled(
                    "スプライトシートを等分するコマ数です。"
                    "コマ番号は左上から右へ数えます");

                // 移動またはアニメーション速度
                float speed = spriteAnimator->Speed();
                if (ImGui::DragFloat(
                        "再生速度",
                        &speed,
                        0.05f,
                        0.0f,
                        10.0f,
                        "%.2f"))
                {
                    spriteAnimator->SetSpeed(speed);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                // 起動時に自動再生するか
                bool playOnStart =
                    spriteAnimator->PlayOnStart();
                if (ImGui::Checkbox(
                        "自動再生",
                        &playOnStart))
                {
                    spriteAnimator->SetPlayOnStart(
                        playOnStart);
                    RecordHistory();
                }

                // 既定アニメーションクリップの表示
                const std::string defaultPreview =
                    spriteAnimator->DefaultClip().empty()
                        ? std::string{ "（先頭クリップ）" }
                        : spriteAnimator->DefaultClip();
                if (ImGui::BeginCombo(
                        "既定クリップ",
                        defaultPreview.c_str()))
                {
                    if (ImGui::Selectable(
                            "（先頭クリップ）",
                            spriteAnimator
                                ->DefaultClip()
                                .empty()))
                    {
                        spriteAnimator->SetDefaultClip(
                            {});
                        RecordHistory();
                    }
                    // 編集中のAnimation Clip
                    for (const auto& clip :
                        spriteAnimator->Clips())
                    {
                        if (ImGui::Selectable(
                                clip.name.c_str(),
                                spriteAnimator
                                    ->DefaultClip()
                                    == clip.name))
                        {
                            spriteAnimator
                                ->SetDefaultClip(
                                    clip.name);
                            RecordHistory();
                        }
                    }
                    ImGui::EndCombo();
                }

                ImGui::SeparatorText("クリップ");
                // 編集するAnimation Clip一覧
                auto& clips = spriteAnimator->Clips();
                // 描画後に削除するClip添字
                std::optional<std::size_t> clipToDelete;
                // 編集中のClip添字
                for (std::size_t clipIndex = 0;
                    clipIndex < clips.size();
                    ++clipIndex)
                {
                    // 編集中のAnimation Clip
                    auto& clip = clips[clipIndex];
                    ImGui::PushID(
                        static_cast<int>(clipIndex)
                        + 82000);
                    // Animation Clip名の入力欄
                    std::array<char, 64> clipNameBuffer{};
                    strncpy_s(
                        clipNameBuffer.data(),
                        clipNameBuffer.size(),
                        clip.name.c_str(),
                        _TRUNCATE);
                    ImGui::SetNextItemWidth(140.0f);
                    if (ImGui::InputText(
                            "名前",
                            clipNameBuffer.data(),
                            clipNameBuffer.size()))
                    {
                        clip.name = clipNameBuffer.data();
                    }
                    if (ImGui::
                        IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }
                    ImGui::SameLine();
                    if (ImGui::SmallButton("削除"))
                    {
                        clipToDelete = clipIndex;
                    }
                    if (m_playing
                        && !clip.name.empty())
                    {
                        ImGui::SameLine();
                        if (ImGui::SmallButton("再生"))
                        {
                            static_cast<void>(
                                spriteAnimator->Play(
                                    clip.name));
                        }
                    }
                    // 開始コマとコマ数
                    int frameRange[2]{
                        clip.startFrame,
                        clip.frameCount };
                    if (ImGui::DragInt2(
                            "開始コマ / コマ数",
                            frameRange))
                    {
                        clip.startFrame = std::max(
                            frameRange[0],
                            0);
                        clip.frameCount = std::max(
                            frameRange[1],
                            1);
                    }
                    if (ImGui::
                        IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }
                    if (ImGui::DragFloat(
                            "コマ/秒",
                            &clip.framesPerSecond,
                            0.5f,
                            0.5f,
                            120.0f,
                            "%.1f"))
                    {
                        clip.framesPerSecond =
                            std::max(
                                clip.framesPerSecond,
                                0.01f);
                    }
                    if (ImGui::
                        IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }
                    if (ImGui::Checkbox(
                            "ループ",
                            &clip.loop))
                    {
                        RecordHistory();
                    }
                    ImGui::Separator();
                    ImGui::PopID();
                }
                if (clipToDelete)
                {
                    clips.erase(
                        clips.begin()
                        + static_cast<std::ptrdiff_t>(
                            *clipToDelete));
                    RecordHistory();
                }
                if (ImGui::Button("クリップを追加"))
                {
                    // 編集中のAnimation Clip
                    SpriteAnimationClip clip;
                    clip.name =
                        "clip"
                        + std::to_string(
                            clips.size() + 1);
                    spriteAnimator->AddClip(
                        std::move(clip));
                    RecordHistory();
                }
                if (spriteAnimator->IsPlaying())
                {
                    ImGui::TextDisabled(
                        "再生中: %s（コマ %d）",
                        spriteAnimator
                            ->ActiveClipName()
                            .c_str(),
                        spriteAnimator->CurrentFrame());
                }
            }
            // 現在編集するTilemap
            else if (auto* tilemap =
                dynamic_cast<
                    TilemapComponent*>(
                        component.get()))
            {
                ImGui::Text(
                    "配置セル: %zu",
                    tilemap->Cells().size());

                // Tilemapの描画順
                auto tilemapSortOrder =
                    tilemap->SortOrder();
                if (ImGui::DragInt(
                        "描画順##Tilemap",
                        &tilemapSortOrder))
                {
                    tilemap->SetSortOrder(
                        tilemapSortOrder);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                ImGui::TextDisabled(
                    "数値が大きいほど手前に表示されます"
                    "（背景／地形／前景の重ね順に）");

                // Tilemapセルの幅と高さ
                auto tileSize =
                    tilemap->TileSize();
                if (ImGui::DragFloat2(
                        "セルサイズ",
                        &tileSize.x,
                        1.0f,
                        1.0f,
                        4096.0f,
                        "%.0f"))
                {
                    tilemap->SetTileSize(
                        tileSize);
                }
                if (ImGui::
                    IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // Tilemap画像の列数と行数
                int atlasGrid[]{
                    static_cast<int>(
                        tilemap->
                            AtlasColumns()),
                    static_cast<int>(
                        tilemap->
                            AtlasRows())
                };
                if (ImGui::DragInt2(
                        "Atlas 列 / 行",
                        atlasGrid))
                {
                    tilemap->SetAtlasGrid(
                        static_cast<
                            std::uint32_t>(
                                std::max(
                                    atlasGrid[0],
                                    1)),
                        static_cast<
                            std::uint32_t>(
                                std::max(
                                    atlasGrid[1],
                                    1)));
                    m_tilePaletteSelectedTile =
                        std::min(
                            m_tilePaletteSelectedTile,
                            tilemap->
                                TileCount() - 1);
                }
                if (ImGui::
                    IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 編集中の色
                auto color =
                    tilemap->Color();
                if (ImGui::ColorEdit4(
                        "色",
                        &color.x))
                {
                    tilemap->SetColor(color);
                }
                if (ImGui::
                    IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // テクスチャの参照パス
                const auto texturePath =
                    PathToUtf8(
                        tilemap->
                            TexturePath());
                ImGui::TextWrapped(
                    "タイルシート: %s",
                    texturePath.empty()
                        ? "（未設定）"
                        : texturePath.c_str());
                ImGui::Button(
                    "画像をここへドロップ##Tilemap",
                    ImVec2{ -1.0f, 0.0f });
                if (ImGui::
                    BeginDragDropTarget())
                {
                    if (const ImGuiPayload*
                        payload =
                            ImGui::
                                AcceptDragDropPayload(
                                    AssetPayload))
                    {
                        // ドロップしたAnimationまたはControllerのパス
                        const auto droppedPath =
                            PathFromUtf8(
                                static_cast<
                                    const char*>(
                                        payload->
                                            Data));
                        if (IsTextureAsset(
                                droppedPath))
                        {
                            try
                            {
                                tilemap->
                                    SetTexturePath(
                                        droppedPath);
                                RecordHistory();
                                SetStatus(
                                    "Tilemapへタイルシートを設定しました");
                            }
                            catch (
                                const std::
                                    exception&
                                        exception)
                            {
                                SetStatus(
                                    exception.what(),
                                    true);
                            }
                        }
                        else
                        {
                            SetStatus(
                                "画像ファイルをドロップしてください",
                                true);
                        }
                    }
                    ImGui::
                        EndDragDropTarget();
                }

                if (!texturePath.empty()
                    && ImGui::Button(
                        "タイルシートを解除"))
                {
                    tilemap->
                        SetTexturePath({});
                    RecordHistory();
                    SetStatus(
                        "Tilemapのタイルシートを解除しました");
                }
                ImGui::TextDisabled(
                    "配置編集は「タイルパレット」タブで行います。");

                ImGui::Separator();
                if (ImGui::Button(
                    "コライダーを生成##Tilemap"))
                {
                    constexpr const char*
                        GeneratedColliderName =
                            "タイルコライダー（自動生成）";
                    // Colliderの配置先Tilemapオブジェクト
                    auto& tilemapObject =
                        tilemap->Owner();
                    // 既存の自動生成Collider
                    std::vector<GameObject*>
                        previousColliders;
                    // 既存Colliderの子GameObject
                    for (auto* child :
                        tilemapObject.Children())
                    {
                        if (child->Name()
                            == GeneratedColliderName)
                        {
                            previousColliders
                                .push_back(child);
                        }
                    }
                    // 削除対象の既存Collider
                    for (auto* child :
                        previousColliders)
                    {
                        m_scene.DestroyGameObject(
                            *child);
                    }

                    // タイルから生成するCollision矩形
                    const auto rects =
                        tilemap
                            ->ComputeCollisionRects();
                    // 新規Colliderに変換する矩形
                    for (const auto& rect : rects)
                    {
                        // 生成したCollider用GameObject
                        auto& colliderObject =
                            m_scene.CreateGameObject(
                                GeneratedColliderName);
                        colliderObject.SetParent(
                            &tilemapObject);
                        colliderObject
                            .GetTransform()
                            .position = {
                                rect.center.x,
                                rect.center.y,
                                0.0f };
                        colliderObject.AddComponent<
                            BoxCollider2DComponent>(
                                rect.size);
                    }
                    RecordHistory();
                    SetStatus(
                        rects.empty()
                            ? "コライダーを生成できるセルがありません"
                            : "Colliderを"
                                + std::to_string(
                                    rects.size())
                                + "個生成しました");
                }
                ImGui::TextDisabled(
                    "配置済みセルをまとめてBox Collider 2D"
                    "の子オブジェクトを生成します（既存の"
                    "生成済みColliderは置き換えられます）。"
                    "当たり判定不要の装飾タイルは別の"
                    "Tilemapへ分けてください。");
            }
            // 現在編集するParallax Layer
            else if (auto* parallax =
                dynamic_cast<
                    ParallaxLayerComponent*>(
                        component.get()))
            {
                // ParallaxまたはJointの参照GameObject
                const auto* reference =
                    m_scene.FindGameObject(
                        parallax->ReferenceId());
                // 追従先のGameObject表示名
                std::string parallaxPreview =
                    parallax->ReferenceId() == 0
                        ? "Main Camera（既定）"
                        : (reference != nullptr
                            ? reference->Name()
                            : "未設定");
                if (ImGui::BeginCombo(
                    "参照##ParallaxLayer",
                    parallaxPreview.c_str()))
                {
                    if (ImGui::Selectable(
                        "Main Camera（既定）",
                        parallax->ReferenceId() == 0))
                    {
                        parallax->SetReferenceId(0);
                        RecordHistory();
                    }
                    // GameObjectまたはアセット候補
                    for (const auto& candidate :
                        m_scene.GameObjects())
                    {
                        if (candidate.get() == selected)
                        {
                            continue;
                        }
                        // 入力欄またはUI要素の表示名
                        std::string label =
                            candidate->Name()
                            + " (ID "
                            + std::to_string(
                                candidate->Id())
                            + ")";
                        if (ImGui::Selectable(
                            label.c_str(),
                            parallax->ReferenceId()
                                == candidate->Id()))
                        {
                            parallax->SetReferenceId(
                                candidate->Id());
                            RecordHistory();
                        }
                    }
                    ImGui::EndCombo();
                }

                // Parallax倍率の編集中コピー
                auto parallaxFactor =
                    parallax->Factor();
                if (ImGui::DragFloat2(
                        "倍率##ParallaxLayer",
                        &parallaxFactor.x,
                        0.01f))
                {
                    parallax->SetFactor(
                        parallaxFactor);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                ImGui::TextDisabled(
                    "参照（既定はMain Camera）の移動量に"
                    "この倍率を掛けた分だけ、このGameObjectを"
                    "追従させます。1.0で参照と同じ速さ、"
                    "0.5で半分の速さ（遠い背景）、0で画面に"
                    "固定、1.0超で参照より速く動きます"
                    "（近景）。背景Tilemapに付けて奥行きの"
                    "あるスクロールを作れます。");
            }
            // 現在編集する2D揺れ物
            else if (auto* sway =
                dynamic_cast<
                    Sway2DComponent*>(
                        component.get()))
            {
                // 2D揺れ物の編集中コピー
                auto swaySettings = sway->Settings();
                // いずれかの欄で値を変えたか
                bool swayChanged = false;
                // いずれかの欄で編集を確定したか
                bool swayEditFinished = false;
                // 直前の欄で編集を確定したかを集計します。
                const auto trackSwayEdit =
                    [&swayEditFinished]()
                    {
                        swayEditFinished =
                            swayEditFinished
                            || ImGui::
                                IsItemDeactivatedAfterEdit();
                    };

                swayChanged |= ImGui::DragFloat2(
                    "先端##Sway2D",
                    &swaySettings.tipOffset.x,
                    1.0f);
                trackSwayEdit();
                swayChanged |= ImGui::DragFloat(
                    "ばね##Sway2D",
                    &swaySettings.stiffness,
                    0.5f,
                    0.0f,
                    10000.0f,
                    "%.1f");
                trackSwayEdit();
                swayChanged |= ImGui::DragFloat(
                    "減衰##Sway2D",
                    &swaySettings.damping,
                    0.1f,
                    0.0f,
                    1000.0f,
                    "%.2f");
                trackSwayEdit();
                swayChanged |= ImGui::SliderFloat(
                    "慣性##Sway2D",
                    &swaySettings.inertia,
                    0.0f,
                    1.0f,
                    "%.2f");
                trackSwayEdit();
                swayChanged |= ImGui::DragFloat2(
                    "重力##Sway2D",
                    &swaySettings.gravity.x,
                    1.0f);
                trackSwayEdit();
                swayChanged |= ImGui::SliderFloat(
                    "最大角度##Sway2D",
                    &swaySettings.maxAngleDegrees,
                    0.0f,
                    180.0f,
                    "%.0f°");
                trackSwayEdit();
                swayChanged |= ImGui::SliderFloat(
                    "風の揺れ幅##Sway2D",
                    &swaySettings.windAmplitudeDegrees,
                    0.0f,
                    90.0f,
                    "%.1f°");
                trackSwayEdit();
                swayChanged |= ImGui::DragFloat(
                    "風の周波数##Sway2D",
                    &swaySettings.windFrequency,
                    0.01f,
                    0.0f,
                    60.0f,
                    "%.2f Hz");
                trackSwayEdit();
                swayChanged |= ImGui::DragFloat(
                    "風の位相##Sway2D",
                    &swaySettings.windPhaseDegrees,
                    1.0f,
                    -360.0f,
                    360.0f,
                    "%.0f°");
                trackSwayEdit();
                if (swayChanged)
                {
                    sway->SetSettings(swaySettings);
                }
                if (swayEditFinished)
                {
                    RecordHistory();
                }

                // 先端を合わせる元のSprite Renderer
                if (const auto* swaySprite =
                        selected->GetComponent<
                            SpriteRendererComponent>();
                    swaySprite != nullptr
                    && ImGui::Button(
                        "Sprite Rendererの大きさから先端を設定##Sway2D"))
                {
                    // Spriteの基準点比率
                    const auto& swayPivot =
                        swaySprite->Pivot();
                    // Spriteの表示サイズ
                    const auto& swaySize =
                        swaySprite->Size();
                    // 基準点から見た反対側の端
                    DirectX::XMFLOAT2 swayTip{
                        (1.0f - 2.0f * swayPivot.x)
                            * swaySize.x,
                        (1.0f - 2.0f * swayPivot.y)
                            * swaySize.y };
                    if (std::abs(swayTip.x)
                            + std::abs(swayTip.y)
                        < 1.0e-3f)
                    {
                        swayTip = { 0.0f, swaySize.y * 0.5f };
                    }
                    swaySettings = sway->Settings();
                    swaySettings.tipOffset = swayTip;
                    sway->SetSettings(swaySettings);
                    RecordHistory();
                }
                ImGui::TextDisabled(
                    "髪・服・飾りなどを回転中心（Sprite Rendererの"
                    "基準点）から揺らします。先端は回転中心から"
                    "垂れ下がる先までのローカル座標です。親が"
                    "動いたり回ったりすると先端が取り残され、"
                    "ばねで静止姿勢へ戻ります。慣性0で移動に"
                    "反応せず、重力（Yは下向き）を入れると垂れ"
                    "下がります。数節に分けて親子でつなぐと、"
                    "しなるように揺れます。アニメーションの回転"
                    "にも上乗せされます。");
            }
            // 現在編集する2D瞬き
            else if (auto* blink =
                dynamic_cast<
                    Blink2DComponent*>(
                        component.get()))
            {
                // 2D瞬きの編集中コピー
                auto blinkSettings = blink->Settings();
                // いずれかの欄で値を変えたか
                bool blinkChanged = false;
                // いずれかの欄で編集を確定したか
                bool blinkEditFinished = false;
                // 直前の欄で編集を確定したかを集計します。
                const auto trackBlinkEdit =
                    [&blinkEditFinished]()
                    {
                        blinkEditFinished =
                            blinkEditFinished
                            || ImGui::
                                IsItemDeactivatedAfterEdit();
                    };

                // シート分割の列数と行数
                int blinkGrid[2]{
                    blinkSettings.columns,
                    blinkSettings.rows };
                if (ImGui::DragInt2(
                    "シート分割（列×行）##Blink2D",
                    blinkGrid))
                {
                    blinkSettings.columns = blinkGrid[0];
                    blinkSettings.rows = blinkGrid[1];
                    blinkChanged = true;
                }
                trackBlinkEdit();
                blinkChanged |= ImGui::DragInt(
                    "開いた目のコマ##Blink2D",
                    &blinkSettings.openFrame);
                trackBlinkEdit();
                blinkChanged |= ImGui::DragInt(
                    "閉じ始めのコマ##Blink2D",
                    &blinkSettings.closingStartFrame);
                trackBlinkEdit();
                blinkChanged |= ImGui::DragInt(
                    "閉じるまでのコマ数##Blink2D",
                    &blinkSettings.closingFrameCount);
                trackBlinkEdit();
                blinkChanged |= ImGui::DragFloat(
                    "途中のコマ秒数##Blink2D",
                    &blinkSettings.frameSeconds,
                    0.005f,
                    0.001f,
                    10.0f,
                    "%.3f 秒");
                trackBlinkEdit();
                blinkChanged |= ImGui::DragFloat(
                    "閉じている秒数##Blink2D",
                    &blinkSettings.closedSeconds,
                    0.005f,
                    0.0f,
                    10.0f,
                    "%.3f 秒");
                trackBlinkEdit();
                blinkChanged |= ImGui::DragFloatRange2(
                    "間隔##Blink2D",
                    &blinkSettings.intervalMinSeconds,
                    &blinkSettings.intervalMaxSeconds,
                    0.05f,
                    0.05f,
                    3600.0f,
                    "最短 %.2f 秒",
                    "最長 %.2f 秒");
                trackBlinkEdit();
                blinkChanged |= ImGui::SliderFloat(
                    "二度瞬きの確率##Blink2D",
                    &blinkSettings.doubleBlinkChance,
                    0.0f,
                    1.0f,
                    "%.2f");
                trackBlinkEdit();
                if (ImGui::Checkbox(
                    "自動で瞬く##Blink2D",
                    &blinkSettings.autoBlink))
                {
                    blinkChanged = true;
                    blinkEditFinished = true;
                }
                if (ImGui::Checkbox(
                    "子のSpriteも切り替える##Blink2D",
                    &blinkSettings.includeChildren))
                {
                    blinkChanged = true;
                    blinkEditFinished = true;
                }
                if (blinkChanged)
                {
                    blink->SetSettings(blinkSettings);
                }
                if (blinkEditFinished)
                {
                    RecordHistory();
                }
                ImGui::TextDisabled(
                    "目のスプライトシートを「開→半目→閉→半目→開」"
                    "のコマで切り替えて瞬きさせます。閉じ始めの"
                    "コマから閉じた目まで連続して並べてください"
                    "（例: 3列1行で0=開、1=半目、2=閉）。左右の目を"
                    "まとめた親に付けると両目が同時に瞬きます。"
                    "Sprite Animatorと同じ対象には使わないでください。");
            }
            // 現在編集する2Dスキン
            else if (auto* skin =
                dynamic_cast<
                    SpriteSkin2DComponent*>(
                        component.get()))
            {
                // 警告文の色
                const ImVec4 skinWarningColor{ 1.0f, 0.35f, 0.30f, 1.0f };
                // 格子を持つSprite Renderer
                const auto* skinSprite =
                    selected->GetComponent<
                        SpriteRendererComponent>();
                if (skinSprite == nullptr)
                {
                    ImGui::TextColored(
                        skinWarningColor,
                        "同じGameObjectにSprite Rendererが必要です");
                }
                ImGui::Text(
                    "ボーン %zu本・%s",
                    skin->Bones().size(),
                    skin->IsBound() ? "バインド済み" : "未バインド");

                // 外すボーンの番号
                std::optional<std::size_t> removedBone;
                // 表示するボーンの番号
                for (std::size_t index = 0;
                    index < skin->Bones().size();
                    ++index)
                {
                    // ボーンにしたGameObject
                    const auto* bone =
                        m_scene.FindGameObject(
                            skin->Bones()[index]);
                    ImGui::BulletText(
                        "%s",
                        bone != nullptr
                            ? bone->Name().c_str()
                            : "（見つかりません）");
                    ImGui::SameLine();
                    // 外すボタンの識別名
                    const std::string removeLabel =
                        "外す##SpriteSkin2DBone"
                        + std::to_string(index);
                    if (ImGui::SmallButton(removeLabel.c_str()))
                    {
                        removedBone = index;
                    }
                }
                if (removedBone.has_value())
                {
                    // 1本を外したボーン一覧
                    auto bones = skin->Bones();
                    bones.erase(
                        bones.begin()
                        + static_cast<std::ptrdiff_t>(*removedBone));
                    skin->SetBones(std::move(bones));
                    static_cast<void>(skin->Bind());
                    RecordHistory();
                }
                if (ImGui::BeginCombo(
                    "ボーンを追加##SpriteSkin2D",
                    "GameObjectを選択"))
                {
                    // ボーンの候補
                    for (const auto& candidate :
                        m_scene.GameObjects())
                    {
                        if (candidate.get() == selected
                            || std::find(
                                skin->Bones().begin(),
                                skin->Bones().end(),
                                candidate->Id())
                                != skin->Bones().end())
                        {
                            continue;
                        }
                        // 候補の表示名
                        const std::string label =
                            candidate->Name()
                            + " (ID "
                            + std::to_string(candidate->Id())
                            + ")";
                        if (ImGui::Selectable(label.c_str()))
                        {
                            // 1本を足したボーン一覧
                            auto bones = skin->Bones();
                            bones.push_back(candidate->Id());
                            skin->SetBones(std::move(bones));
                            static_cast<void>(skin->Bind());
                            RecordHistory();
                        }
                    }
                    ImGui::EndCombo();
                }

                // 鎖のボーン数
                int* const chainCount =
                    ImGui::GetStateStorage()->GetIntRef(
                        ImGui::GetID("SpriteSkin2DChainCount"),
                        3);
                // 鎖に揺れ物を付けるか
                bool* const chainSway =
                    ImGui::GetStateStorage()->GetBoolRef(
                        ImGui::GetID("SpriteSkin2DChainSway"),
                        true);
                ImGui::SetNextItemWidth(120.0f);
                if (ImGui::DragInt(
                    "本##SpriteSkin2DChainCount",
                    chainCount))
                {
                    *chainCount = std::clamp(*chainCount, 1, 16);
                }
                ImGui::SameLine();
                ImGui::Checkbox(
                    "揺れ物も付ける##SpriteSkin2D",
                    chainSway);
                ImGui::BeginDisabled(skinSprite == nullptr);
                if (ImGui::Button(
                    "ボーンの鎖を作成##SpriteSkin2D"))
                {
                    // 作ったボーン
                    const auto bones = skin->CreateBoneChain(
                        *chainCount,
                        *chainSway);
                    RecordHistory();
                    SetStatus(
                        std::to_string(bones.size())
                        + "本のボーンを作成しました");
                }
                ImGui::EndDisabled();

                ImGui::BeginDisabled(skin->Bones().empty());
                if (ImGui::Button(
                    "現在の姿勢でバインド##SpriteSkin2D"))
                {
                    if (skin->Bind())
                    {
                        RecordHistory();
                    }
                    else
                    {
                        SetStatus(
                            "バインドできません。Sprite Rendererと"
                            "全てのボーンが必要です");
                    }
                }
                ImGui::SameLine();
                if (ImGui::Button(
                    "重みを付け直す##SpriteSkin2D")
                    && skin->ComputeAutomaticWeights())
                {
                    RecordHistory();
                }
                ImGui::EndDisabled();

                // 自動の重みの距離減衰
                float falloff = skin->WeightFalloff();
                if (ImGui::DragFloat(
                    "重みの減衰##SpriteSkin2D",
                    &falloff,
                    0.05f,
                    0.5f,
                    16.0f,
                    "%.2f"))
                {
                    skin->SetWeightFalloff(falloff);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    static_cast<void>(
                        skin->ComputeAutomaticWeights());
                    RecordHistory();
                }
                if (skinSprite != nullptr
                    && skin->IsBound()
                    && (skinSprite->MeshColumns()
                            != skin->BoundColumns()
                        || skinSprite->MeshRows()
                            != skin->BoundRows()))
                {
                    ImGui::TextColored(
                        skinWarningColor,
                        "メッシュ分割が変わったため、バインドし直してください");
                }
                ImGui::TextDisabled(
                    "ボーンにしたGameObjectの動きに合わせて、Spriteの"
                    "メッシュ（Sprite Rendererのメッシュ分割）を曲げます。"
                    "「ボーンの鎖を作成」は基準点から反対側の端まで"
                    "子のボーンを並べてバインドします。揺れ物も付けると、"
                    "髪や服がしなるように揺れます。ボーンを動かす前の"
                    "姿勢が基準で、姿勢を変えた後は「現在の姿勢で"
                    "バインド」で基準を取り直せます。");
            }
            // 現在編集する2Dリグ
            else if (auto* rig =
                dynamic_cast<
                    Rig2DComponent*>(
                        component.get()))
            {
                // 編集中のパラメータ一覧
                auto parameters = rig->Parameters();
                // 一覧のいずれかを変えたか
                bool parametersChanged = false;
                // 編集を確定したか
                bool parametersEditFinished = false;
                // プレビューの値を変えたか
                bool previewChanged = false;
                // 削除するパラメータの番号
                std::optional<std::size_t> removedParameter;
                // 表示するパラメータの番号
                for (std::size_t index = 0;
                    index < parameters.size();
                    ++index)
                {
                    // 編集するパラメータ
                    auto& parameter = parameters[index];
                    ImGui::PushID(static_cast<int>(index) + 93000);
                    ImGui::SeparatorText(parameter.name.c_str());
                    if (ImGui::SliderFloat(
                        "値",
                        &parameter.value,
                        parameter.minimum,
                        parameter.maximum,
                        "%.2f"))
                    {
                        parametersChanged = true;
                        previewChanged = true;
                    }
                    parametersEditFinished =
                        parametersEditFinished
                        || ImGui::IsItemDeactivatedAfterEdit();
                    // パラメータ名の入力欄
                    std::array<char, 65> parameterNameBuffer{};
                    strncpy_s(
                        parameterNameBuffer.data(),
                        parameterNameBuffer.size(),
                        parameter.name.c_str(),
                        _TRUNCATE);
                    if (ImGui::InputText(
                        "名前",
                        parameterNameBuffer.data(),
                        parameterNameBuffer.size())
                        && parameterNameBuffer[0] != '\0')
                    {
                        parameter.name = parameterNameBuffer.data();
                        parametersChanged = true;
                    }
                    parametersEditFinished =
                        parametersEditFinished
                        || ImGui::IsItemDeactivatedAfterEdit();
                    parametersChanged |= ImGui::DragFloatRange2(
                        "範囲",
                        &parameter.minimum,
                        &parameter.maximum,
                        0.1f);
                    parametersEditFinished =
                        parametersEditFinished
                        || ImGui::IsItemDeactivatedAfterEdit();
                    parametersChanged |= ImGui::DragFloat(
                        "既定値",
                        &parameter.defaultValue,
                        0.05f);
                    parametersEditFinished =
                        parametersEditFinished
                        || ImGui::IsItemDeactivatedAfterEdit();
                    parametersChanged |= ImGui::DragFloat(
                        "自動の揺れ幅",
                        &parameter.autoAmplitude,
                        0.01f,
                        0.0f,
                        1000.0f);
                    parametersEditFinished =
                        parametersEditFinished
                        || ImGui::IsItemDeactivatedAfterEdit();
                    parametersChanged |= ImGui::DragFloat(
                        "自動の周波数",
                        &parameter.autoFrequency,
                        0.01f,
                        0.0f,
                        60.0f,
                        "%.2f Hz");
                    parametersEditFinished =
                        parametersEditFinished
                        || ImGui::IsItemDeactivatedAfterEdit();
                    if (ImGui::SmallButton("削除"))
                    {
                        removedParameter = index;
                    }
                    ImGui::PopID();
                }
                if (removedParameter.has_value())
                {
                    parameters.erase(
                        parameters.begin()
                        + static_cast<std::ptrdiff_t>(
                            *removedParameter));
                    parametersChanged = true;
                    parametersEditFinished = true;
                }
                if (ImGui::Button("パラメータを追加##Rig2D"))
                {
                    // 重複しない新しい名前の番号
                    std::size_t suffix = parameters.size() + 1;
                    // 追加するパラメータ
                    Rig2DParameter added{};
                    do
                    {
                        added.name =
                            "Parameter" + std::to_string(suffix++);
                    }
                    while (std::any_of(
                        parameters.begin(),
                        parameters.end(),
                        // 同名か判定します(existing: 登録済みのパラメータ)。
                        [&added](const Rig2DParameter& existing)
                        {
                            return existing.name == added.name;
                        }));
                    parameters.push_back(std::move(added));
                    parametersChanged = true;
                    parametersEditFinished = true;
                }
                if (parametersChanged)
                {
                    rig->SetParameters(std::move(parameters));
                }
                if (previewChanged)
                {
                    rig->ApplyToHierarchy();
                }
                ImGui::SameLine();
                if (ImGui::Button("既定値に戻す##Rig2D"))
                {
                    rig->ResetParameters();
                    rig->ApplyToHierarchy();
                    parametersEditFinished = true;
                }
                ImGui::SameLine();
                if (ImGui::Button("基準姿勢に戻す##Rig2D"))
                {
                    rig->RestoreHierarchyRestPose();
                    parametersEditFinished = true;
                }
                if (parametersEditFinished)
                {
                    RecordHistory();
                }
                ImGui::TextDisabled(
                    "顔の向きや目の開きなどを名前付きの値にまとめ、"
                    "子孫のKeyform 2Dがその値に合わせて部品を動かします。"
                    "値を動かすと編集中でも姿勢を確認できます。"
                    "自動の揺れ幅を入れると、呼吸のように値が揺れ続けます。");
            }
            // 現在編集する2Dキーフォーム
            else if (auto* keyform =
                dynamic_cast<
                    Keyform2DComponent*>(
                        component.get()))
            {
                // 警告文の色
                const ImVec4 keyformWarningColor{ 1.0f, 0.35f, 0.30f, 1.0f };
                // 値を読むリグ
                auto* keyformRig =
                    selected->GetComponentInParent<
                        Rig2DComponent>(true);
                if (keyformRig == nullptr)
                {
                    ImGui::TextColored(
                        keyformWarningColor,
                        "自身か親のGameObjectにRig 2Dが必要です");
                }
                ImGui::Text(
                    "基準姿勢: %s",
                    keyform->HasRestPose() ? "記録済み" : "未記録");
                if (ImGui::Button("現在の姿勢を基準姿勢として記録##Keyform2D"))
                {
                    keyform->CaptureRestPose();
                    RecordHistory();
                }

                // 編集中のチャンネル
                auto channels = keyform->Channels();
                // キーの値を変えたか
                bool keysChanged = false;
                // 編集を確定したか
                bool keysEditFinished = false;
                // 後で実行するキーの操作(0=姿勢を記録, 1=メッシュを記録, 2=削除)
                int keyAction = -1;
                // 操作するキーのパラメータ名
                std::string actionParameter;
                // 操作するキーの値
                float actionValue{};
                // 表示するチャンネルの番号
                for (std::size_t channelIndex = 0;
                    channelIndex < channels.size();
                    ++channelIndex)
                {
                    // 編集するチャンネル
                    auto& channel = channels[channelIndex];
                    ImGui::SeparatorText(channel.parameter.c_str());
                    // 表示するキーの番号
                    for (std::size_t keyIndex = 0;
                        keyIndex < channel.keys.size();
                        ++keyIndex)
                    {
                        // 編集するキー
                        auto& key = channel.keys[keyIndex];
                        ImGui::PushID(
                            static_cast<int>(
                                channelIndex * 1000 + keyIndex)
                            + 94000);
                        keysChanged |= ImGui::DragFloat(
                            "値", &key.value, 0.05f);
                        keysEditFinished = keysEditFinished
                            || ImGui::IsItemDeactivatedAfterEdit();
                        keysChanged |= ImGui::DragFloat2(
                            "移動", &key.positionOffset.x, 0.5f);
                        keysEditFinished = keysEditFinished
                            || ImGui::IsItemDeactivatedAfterEdit();
                        keysChanged |= ImGui::DragFloat(
                            "回転",
                            &key.rotationDegrees,
                            0.5f,
                            -360.0f,
                            360.0f,
                            "%.1f°");
                        keysEditFinished = keysEditFinished
                            || ImGui::IsItemDeactivatedAfterEdit();
                        keysChanged |= ImGui::DragFloat2(
                            "拡縮", &key.scale.x, 0.01f);
                        keysEditFinished = keysEditFinished
                            || ImGui::IsItemDeactivatedAfterEdit();
                        keysChanged |= ImGui::SliderFloat(
                            "不透明度", &key.opacity, 0.0f, 1.0f);
                        keysEditFinished = keysEditFinished
                            || ImGui::IsItemDeactivatedAfterEdit();
                        ImGui::TextDisabled(
                            "頂点の移動: %zu頂点",
                            key.vertexOffsets.size());
                        if (ImGui::SmallButton("姿勢を記録"))
                        {
                            keyAction = 0;
                        }
                        ImGui::SameLine();
                        if (ImGui::SmallButton("メッシュを記録"))
                        {
                            keyAction = 1;
                        }
                        ImGui::SameLine();
                        if (ImGui::SmallButton("削除"))
                        {
                            keyAction = 2;
                        }
                        if (keyAction >= 0 && actionParameter.empty())
                        {
                            actionParameter = channel.parameter;
                            actionValue = key.value;
                        }
                        ImGui::PopID();
                    }
                }
                if (keysChanged)
                {
                    keyform->SetChannels(std::move(channels));
                    if (keyformRig != nullptr)
                    {
                        keyformRig->ApplyToHierarchy();
                    }
                }
                if (keyAction == 0)
                {
                    static_cast<void>(keyform->RecordPoseKey(
                        actionParameter,
                        actionValue));
                    keysEditFinished = true;
                }
                else if (keyAction == 1)
                {
                    static_cast<void>(keyform->RecordMeshKey(
                        actionParameter,
                        actionValue));
                    keysEditFinished = true;
                }
                else if (keyAction == 2)
                {
                    static_cast<void>(keyform->RemoveKey(
                        actionParameter,
                        actionValue));
                    keysEditFinished = true;
                }

                if (keyformRig != nullptr
                    && !keyformRig->Parameters().empty())
                {
                    // キーを追加するパラメータの番号
                    int* const parameterIndex =
                        ImGui::GetStateStorage()->GetIntRef(
                            ImGui::GetID("Keyform2DParameter"),
                            0);
                    *parameterIndex = std::clamp(
                        *parameterIndex,
                        0,
                        static_cast<int>(
                            keyformRig->Parameters().size()) - 1);
                    // キーを追加するパラメータ
                    const auto& target = keyformRig->Parameters()[
                        static_cast<std::size_t>(*parameterIndex)];
                    if (ImGui::BeginCombo(
                        "パラメータ##Keyform2D",
                        target.name.c_str()))
                    {
                        // 候補のパラメータの番号
                        for (int index = 0;
                            index
                                < static_cast<int>(
                                    keyformRig->Parameters().size());
                            ++index)
                        {
                            if (ImGui::Selectable(
                                keyformRig->Parameters()[
                                    static_cast<std::size_t>(index)]
                                    .name.c_str(),
                                index == *parameterIndex))
                            {
                                *parameterIndex = index;
                            }
                        }
                        ImGui::EndCombo();
                    }
                    if (ImGui::Button(
                        "現在の値で姿勢をキーに記録##Keyform2D"))
                    {
                        if (!keyform->HasRestPose())
                        {
                            keyform->CaptureRestPose();
                        }
                        static_cast<void>(keyform->RecordPoseKey(
                            target.name,
                            keyformRig->ParameterValue(target.name)));
                        keysEditFinished = true;
                    }
                }
                if (keysEditFinished)
                {
                    RecordHistory();
                }
                ImGui::TextDisabled(
                    "親のRig 2Dのパラメータの値に合わせて、この部品の"
                    "位置・回転・拡縮・不透明度・メッシュの頂点をキーの"
                    "間で補間します。パラメータを既定値にして基準姿勢を"
                    "記録し、値を変えて部品を動かしてから「姿勢を記録」"
                    "します。「メッシュを記録」はボーンなどで曲げた形を"
                    "頂点の移動として保存します（記録後はボーンを元に"
                    "戻してください）。");
            }
            else if (auto* listener =
                dynamic_cast<AudioListenerComponent*>(
                    component.get()))
            {
                // Audio Listenerが現在有効か
                const bool isActive =
                    m_graphics.Audio().ActiveListener()
                    == listener;
                ImGui::Text(
                    "状態: %s",
                    isActive ? "有効" : "待機中");
                ImGui::TextWrapped(
                    "GameObjectの位置と向きを3D音声の聴取位置として使用します。");
                ImGui::TextDisabled(
                    "通常はメインカメラに1つ追加します");
            }
            // 現在編集するAudio Source
            else if (auto* audio = dynamic_cast<AudioSourceComponent*>(component.get()))
            {
                // 音声ファイルのパス
                const auto audioPath = PathToUtf8(audio->AudioPath());
                ImGui::TextWrapped(
                    "WAV / OGG: %s",
                    audioPath.empty() ? "（未設定）" : audioPath.c_str());
                ImGui::TextDisabled(
                    "アセットブラウザーから WAV / OGG をドロップできます");

                // 音声をストリーミング再生するか
                bool audioStreaming =
                    audio->IsStreaming();
                if (ImGui::Checkbox(
                        "ストリーミング再生",
                        &audioStreaming))
                {
                    try
                    {
                        audio->SetStreaming(
                            audioStreaming);
                        RecordHistory();
                    }
                    // 失敗原因の詳細
                    catch (const std::exception&
                        exception)
                    {
                        SetStatus(
                            exception.what(),
                            true);
                    }
                }
                ImGui::SameLine();
                ImGui::TextDisabled(
                    "長尺BGM向け（3D定位は非対応）");
                // 音声の出力先
                int audioBus = static_cast<int>(
                    audio->Bus());
                if (ImGui::Combo(
                        "バス",
                        &audioBus,
                        "効果音\0BGM\0"))
                {
                    audio->SetBus(
                        static_cast<AudioBus>(
                            audioBus));
                    RecordHistory();
                }

                if (ImGui::BeginDragDropTarget())
                {
                    // ドロップしたアセット情報
                    if (const ImGuiPayload* payload =
                        ImGui::AcceptDragDropPayload(AssetPayload))
                    {
                        // ドロップしたAnimationまたはControllerのパス
                        const auto droppedPath = PathFromUtf8(
                            static_cast<const char*>(payload->Data));
                        if (!IsAudioAsset(droppedPath))
                        {
                            SetStatus(
                                "WAV / OGG ファイルをドロップしてください",
                                true);
                        }
                        else
                        {
                            try
                            {
                                audio->SetAudioPath(droppedPath);
                                RecordHistory();
                                SetStatus("音声を割り当てました");
                            }
                            // 失敗原因の詳細
                            catch (const std::exception& exception)
                            {
                                SetStatus(exception.what(), true);
                            }
                        }
                    }
                    ImGui::EndDragDropTarget();
                }

                ImGui::BeginDisabled(
                    m_selectedAsset.empty()
                    || !IsAudioAsset(m_selectedAsset));
                if (ImGui::Button("選択中の音声を割り当て"))
                {
                    try
                    {
                        audio->SetAudioPath(m_selectedAsset);
                        RecordHistory();
                        SetStatus("音声を割り当てました");
                    }
                    // 失敗原因の詳細
                    catch (const std::exception& exception)
                    {
                        SetStatus(exception.what(), true);
                    }
                }
                ImGui::EndDisabled();

                // 音声の音量
                float volume = audio->Volume();
                if (ImGui::SliderFloat(
                    "音量",
                    &volume,
                    0.0f,
                    1.0f,
                    "%.2f"))
                {
                    audio->SetVolume(volume);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 音声のピッチ
                float pitch = audio->Pitch();
                if (ImGui::SliderFloat(
                    "ピッチ",
                    &pitch,
                    -1.0f,
                    1.0f,
                    "%.2f"))
                {
                    audio->SetPitch(pitch);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 3D位置音響を有効にするか
                bool spatial = audio->IsSpatial();
                if (ImGui::Checkbox("3D空間オーディオ", &spatial))
                {
                    try
                    {
                        audio->SetSpatial(spatial);
                        RecordHistory();
                    }
                    // 失敗原因の詳細
                    catch (const std::exception& exception)
                    {
                        SetStatus(exception.what(), true);
                    }
                }

                // 2D音声の左右定位
                float pan = audio->Pan();
                ImGui::BeginDisabled(spatial);
                if (ImGui::SliderFloat(
                    "パン（左右）",
                    &pan,
                    -1.0f,
                    1.0f,
                    "%.2f"))
                {
                    audio->SetPan(pan);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                ImGui::EndDisabled();

                if (spatial)
                {
                    // 3D音声の最小距離
                    float minimumDistance =
                        audio->MinimumDistance();
                    if (ImGui::DragFloat(
                        "最小距離",
                        &minimumDistance,
                        0.1f,
                        0.01f,
                        1000.0f,
                        "%.2f"))
                    {
                        audio->SetMinimumDistance(
                            minimumDistance);
                    }
                    if (ImGui::IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }

                    // 3D音声の最大距離
                    float maximumDistance =
                        audio->MaximumDistance();
                    if (ImGui::DragFloat(
                        "最大距離",
                        &maximumDistance,
                        0.1f,
                        0.02f,
                        10000.0f,
                        "%.2f"))
                    {
                        audio->SetMaximumDistance(
                            maximumDistance);
                    }
                    if (ImGui::IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }
                    ImGui::TextDisabled(
                        "最小距離までは等音量、最大距離で無音");
                    if (m_graphics.Audio().ActiveListener()
                        == nullptr)
                    {
                        ImGui::TextColored(
                            ImVec4{ 1.0f, 0.65f, 0.25f, 1.0f },
                            "有効なAudioListenerがありません");
                    }
                }

                // 音声またはAnimationを繰り返すか
                bool loop = audio->Loop();
                if (ImGui::Checkbox("ループ", &loop))
                {
                    audio->SetLoop(loop);
                    RecordHistory();
                }

                // 起動時に自動再生するか
                bool playOnStart = audio->PlayOnStart();
                if (ImGui::Checkbox(
                    "ゲーム開始時に再生",
                    &playOnStart))
                {
                    audio->SetPlayOnStart(playOnStart);
                    RecordHistory();
                }

                // 音声状態の表示名
                const char* stateName = "停止";
                if (audio->State() == DirectX::PLAYING)
                {
                    stateName = "再生中";
                }
                else if (audio->State() == DirectX::PAUSED)
                {
                    stateName = "一時停止";
                }
                ImGui::Text("状態: %s", stateName);

                ImGui::BeginDisabled(audioPath.empty());
                if (ImGui::Button("再生"))
                {
                    audio->Play();
                }
                ImGui::SameLine();
                if (ImGui::Button("One Shot"))
                {
                    audio->PlayOneShot();
                }
                ImGui::SameLine();
                if (ImGui::Button("一時停止"))
                {
                    audio->Pause();
                }
                ImGui::SameLine();
                if (ImGui::Button("再開"))
                {
                    audio->Resume();
                }
                if (ImGui::Button("停止"))
                {
                    audio->Stop();
                }
                ImGui::EndDisabled();

                if (!audioPath.empty())
                {
                    ImGui::SameLine();
                    if (ImGui::Button("音声を解除"))
                    {
                        audio->SetAudioPath({});
                        RecordHistory();
                        SetStatus("音声を解除しました");
                    }
                }
            }
            // TextまたはAction名の入力
            else if (auto* text = dynamic_cast<TextRendererComponent*>(component.get()))
            {
                // 表示本文の入力バッファ
                std::array<char, 512> textBuffer{};
                strncpy_s(
                    textBuffer.data(),
                    textBuffer.size(),
                    text->Text().c_str(),
                    _TRUNCATE);
                if (ImGui::InputTextMultiline(
                    "テキスト",
                    textBuffer.data(),
                    textBuffer.size(),
                    ImVec2{ -1.0f, 72.0f }))
                {
                    try
                    {
                        text->SetText(textBuffer.data());
                    }
                    // 失敗原因の詳細
                    catch (const std::exception& exception)
                    {
                        SetStatus(exception.what(), true);
                    }
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 書体を探すフォントファイル(なしはシステムの書体)
                std::string fontAsset = PathToUtf8(text->FontAsset());
                if (DrawAssetReferenceField(
                        "フォントファイル",
                        nlohmann::json{ { "assetType", "font" } },
                        fontAsset))
                {
                    text->SetFontAsset(PathFromUtf8(fontAsset));
                    RecordHistory();
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "TTF・OTF・TTCを指定すると、ゲームに同梱したファイルから書体を探します。\n"
                        "書体名がファイルに無ければ先頭の書体で描きます。なしはWindowsの書体です。");
                }

                // 文字の表示サイズ
                float fontSize = text->FontSize();
                if (ImGui::SliderFloat(
                    "文字サイズ",
                    &fontSize,
                    8.0f,
                    128.0f,
                    "%.0f px"))
                {
                    text->SetFontSize(fontSize);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // テキスト領域の幅と高さ
                auto layoutSize = text->LayoutSize();
                if (ImGui::DragFloat2(
                    "レイアウトサイズ",
                    &layoutSize.x,
                    1.0f, 0.0f, 0.0f,
                    "%.0f px"))
                {
                    text->SetLayoutSize(layoutSize);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                ImGui::TextDisabled("0 はテキストに合わせた自動サイズ");

                // テキストを自動折返しするか
                bool wordWrap = text->WordWrap();
                if (ImGui::Checkbox("自動折り返し", &wordWrap))
                {
                    text->SetWordWrap(wordWrap);
                    RecordHistory();
                }
                if (wordWrap && text->LayoutSize().x <= 0.0f)
                {
                    ImGui::TextDisabled("折り返しにはレイアウト幅を指定してください");
                }

                // レイアウトサイズからはみ出した文字を切らずに描くか
                bool overflow = text->Overflow();
                if (ImGui::Checkbox("はみ出しを切らない", &overflow))
                {
                    text->SetOverflow(overflow);
                    RecordHistory();
                }

                // 横揃え方法の候補
                constexpr const char* horizontalAlignmentNames[] = {
                    "左揃え",
                    "中央揃え",
                    "右揃え"
                };
                // 選択中の横揃え方法
                int horizontalAlignment =
                    static_cast<int>(text->HorizontalAlignment());
                if (ImGui::Combo(
                    "横方向",
                    &horizontalAlignment,
                    horizontalAlignmentNames,
                    static_cast<int>(std::size(horizontalAlignmentNames))))
                {
                    text->SetHorizontalAlignment(
                        static_cast<TextHorizontalAlignment>(
                            horizontalAlignment));
                    RecordHistory();
                }

                // 縦揃え方法の候補
                constexpr const char* verticalAlignmentNames[] = {
                    "上揃え",
                    "中央揃え",
                    "下揃え"
                };
                // 選択中の縦揃え方法
                int verticalAlignment =
                    static_cast<int>(text->VerticalAlignment());
                if (ImGui::Combo(
                    "縦方向",
                    &verticalAlignment,
                    verticalAlignmentNames,
                    static_cast<int>(std::size(verticalAlignmentNames))))
                {
                    text->SetVerticalAlignment(
                        static_cast<TextVerticalAlignment>(
                            verticalAlignment));
                    RecordHistory();
                }

                // 編集中の色
                auto color = text->Color();
                if (ImGui::ColorEdit4("文字色", &color.x))
                {
                    text->SetColor(color);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // Textの描画順
                auto textSortOrder = text->SortOrder();
                if (ImGui::DragInt("描画順", &textSortOrder))
                {
                    text->SetSortOrder(textSortOrder);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                ImGui::TextDisabled(
                    "数値が大きいほど手前に表示されます");

                ImGui::Text("フォント: %s", text->FontFamily().c_str());
            }
            // 現在編集するBillboard
            else if (auto* billboard =
                dynamic_cast<BillboardComponent*>(
                    component.get()))
            {
                // Billboardの向け方候補
                static constexpr const char* modeNames[]{
                    "カメラの位置を向く",
                    "画面と平行（カメラの向きに合わせる）",
                    "立ったままカメラの位置を向く",
                    "立ったまま画面の向きに合わせる",
                    "指定した座標を向く"
                };
                // 選択中のBillboardの向け方
                int mode = static_cast<int>(
                    billboard->Mode());
                if (ImGui::Combo(
                        "向け方",
                        &mode,
                        modeNames,
                        static_cast<int>(
                            std::size(modeNames))))
                {
                    billboard->SetMode(
                        static_cast<BillboardMode>(mode));
                    RecordHistory();
                }
                showItemTooltip(
                    "「位置を向く」は板ごとにカメラの座標へ向くので、"
                    "画面の端の板はこちらへ振り向くように回って"
                    "見えます。「画面と平行」はどこにあっても同じ"
                    "向きになるので歪みません（板状の絵はこちらが"
                    "自然）。「立ったまま」は上下に傾かないので、"
                    "木・草・頭上のHPバーに向きます。");

                // Billboardの前向き候補
                static constexpr const char* axisNames[]{
                    "上（+Y）… Planeの画像",
                    "前（+Z）… モデルの正面"
                };
                // Billboardの前向き
                int axis = static_cast<int>(
                    billboard->FacingAxis());
                if (ImGui::Combo(
                        "向ける面",
                        &axis,
                        axisNames,
                        static_cast<int>(
                            std::size(axisNames))))
                {
                    billboard->SetFacingAxis(
                        static_cast<BillboardFacingAxis>(
                            axis));
                    RecordHistory();
                }
                showItemTooltip(
                    "Mesh RendererのPlaneは面が真上（+Y）を向いて"
                    "いるので、画像を貼る用途では「上」のままで"
                    "構いません。");

                if (billboard->Mode()
                    == BillboardMode::LookAtPosition)
                {
                    // Billboardが向く座標
                    auto target =
                        billboard->TargetPosition();
                    if (ImGui::DragFloat3(
                            "向く座標",
                            &target.x,
                            0.1f))
                    {
                        billboard->SetTargetPosition(
                            target);
                    }
                    if (ImGui::IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }
                }
                else if (m_scene.MainCamera() == nullptr)
                {
                    ImGui::TextDisabled(
                        "メインカメラが無いので向きません");
                }
                ImGui::TextDisabled(
                    "向くのは再生中だけです"
                    "（シーンビューでは編集した向きのまま）");
            }
            // 現在編集するNetwork Identity
            else if (auto* identity = dynamic_cast<NetworkIdentityComponent*>(component.get()))
            {
                // Scene Key
                std::array<char, 65> key{};
                strncpy_s(key.data(), key.size(), identity->SceneKey().c_str(), _TRUNCATE);
                ImGui::BeginDisabled(m_playing);
                if (ImGui::InputText("Scene Key", key.data(), key.size()))
                {
                    try { identity->SetSceneKey(key.data()); RecordHistory(); }
                    // 失敗原因の詳細
                    catch (const std::exception& error) { SetStatus(error.what(), true); }
                }
                // Network Identityをホスト専用にするか
                bool hostOnly = identity->HostOnlySimulation();
                if (ImGui::Checkbox("ホストだけで移動・物理・Scriptを実行", &hostOnly))
                { identity->SetHostOnlySimulation(hostOnly); RecordHistory(); }
                // Network補間時間
                float interpolation = identity->InterpolationSeconds();
                if (ImGui::SliderFloat("補間時間（秒）", &interpolation, 0, 1))
                { identity->SetInterpolationSeconds(interpolation); RecordHistory(); }
                ImGui::EndDisabled();
                ImGui::TextWrapped("固定オブジェクトは双方で同じ一意なScene Keyを指定します。同期Prefabでは空にします。rootに配置してください。");
                ImGui::Text("通信ID: %u / 所有者: %u", identity->NetworkId(), identity->OwnerPeer());
            }
            else if (auto* rotator = dynamic_cast<RotatorComponent*>(component.get()))
            {
                // RotatorまたはRigidbodyの速度
                auto velocity = rotator->AngularVelocity();
                if (ImGui::DragFloat3("回転速度", &velocity.x, 0.01f))
                {
                    rotator->SetAngularVelocity(velocity);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
            }
            // 現在編集するNative Script
            else if (auto* nativeScript =
                dynamic_cast<NativeScriptComponent*>(
                    component.get()))
            {
                ImGui::TextWrapped(
                    "登録型: %s",
                    nativeScript->ScriptType().c_str());
                ImGui::PushTextWrapPos(0.0f);
                if (nativeScript->IsResolved())
                {
                    ImGui::TextColored(
                        ImVec4{ 0.3f, 0.9f, 0.45f, 1.0f },
                        "状態: Game Moduleに接続済み");
                }
                else
                {
                    ImGui::TextColored(
                        ImVec4{ 1.0f, 0.55f, 0.25f, 1.0f },
                        "状態: 未解決");
                }
                ImGui::PopTextWrapPos();
                if (!nativeScript->LastError().empty())
                {
                    ImGui::TextWrapped(
                        "詳細: %s",
                        nativeScript->LastError().c_str());
                }

                static NativeScriptComponent*
                    editedNativeScript{};
                static std::array<char, 4096>
                    nativePropertiesBuffer{};
                if (editedNativeScript != nativeScript)
                {
                    editedNativeScript = nativeScript;
                    nativePropertiesBuffer.fill('\0');
                    strncpy_s(
                        nativePropertiesBuffer.data(),
                        nativePropertiesBuffer.size(),
                        nativeScript->PropertiesJson().c_str(),
                        _TRUNCATE);
                }

                // 型付きプロパティ欄を表示できるか
                bool hasTypedSchema{};
                // 公開プロパティのスキーマJSON
                const auto schemaJson =
                    nativeScript->PropertiesSchemaJson();
                const auto liveSchema = nlohmann::json::parse(schemaJson, nullptr, false);
                const bool liveEditable = liveSchema.is_object()
                    && liveSchema.contains("liveEditable") && liveSchema["liveEditable"].is_boolean()
                    && liveSchema["liveEditable"].get<bool>();
                const bool propertiesLocked = m_playing && !liveEditable;
                // Suspend the outer Play-mode lock only for native property controls.
                ImGui::EndDisabled();
                if (m_playing && liveEditable)
                    ImGui::TextWrapped("再生中の変更は即時反映されます。停止すると編集前の値に戻ります。");
                if (!schemaJson.empty())
                {
                    try
                    {
                        // Native Scriptの公開値
                        auto properties = nlohmann::json::parse(
                            nativeScript->PropertiesJson());
                        ImGui::SeparatorText("公開プロパティ");
                        ImGui::BeginDisabled(propertiesLocked);
                        // 公開プロパティの編集結果
                        const auto edit =
                            DrawNativeScriptProperties(
                                properties,
                                schemaJson,
                                [this](
                                    const char* controlId,
                                    const nlohmann::json& field,
                                    std::string& value)
                                {
                                    return
                                        DrawAssetReferenceField(
                                            controlId,
                                            field,
                                            value);
                                });
                        ImGui::EndDisabled();
                        hasTypedSchema = edit.hasSchema;
                        if (!edit.error.empty())
                        {
                            ImGui::TextColored(
                                ImVec4{ 1.0f, 0.55f, 0.25f, 1.0f },
                                "Inspectorスキーマ: %s",
                                edit.error.c_str());
                        }
                        if (edit.changed && !propertiesLocked)
                        {
                            if (m_playing)
                                nativeScript->ApplyPropertiesJsonLive(properties.dump());
                            else
                                nativeScript->SetPropertiesJson(properties.dump());
                            nativePropertiesBuffer.fill('\0');
                            strncpy_s(
                                nativePropertiesBuffer.data(),
                                nativePropertiesBuffer.size(),
                                nativeScript->PropertiesJson().c_str(),
                                _TRUNCATE);
                            SetStatus(
                                "C++ Componentの公開プロパティを更新しました");
                        }
                        if (edit.committed && !m_playing)
                        {
                            RecordHistory();
                        }
                    }
                    // 失敗原因の詳細
                    catch (const std::exception& exception)
                    {
                        SetStatus(
                            exception.what(),
                            true);
                    }
                }

                // 生JSON欄を表示するか
                const bool showRawJson = !hasTypedSchema
                    || ImGui::CollapsingHeader(
                        "詳細設定 (Properties JSON)");
                if (showRawJson)
                {
                    ImGui::BeginDisabled(propertiesLocked);
                    ImGui::InputTextMultiline(
                        "Properties JSON",
                        nativePropertiesBuffer.data(),
                        nativePropertiesBuffer.size(),
                        ImVec2{ -1.0f, 90.0f });

                    if (ImGui::Button("JSONを適用"))
                    {
                        try
                        {
                            if (m_playing)
                                nativeScript->ApplyPropertiesJsonLive(nativePropertiesBuffer.data());
                            else
                            {
                                nativeScript->SetPropertiesJson(nativePropertiesBuffer.data());
                                RecordHistory();
                            }
                            SetStatus(
                                "C++ ComponentのPropertiesを更新しました");
                        }
                        // 失敗原因の詳細
                        catch (const std::exception& exception)
                        {
                            SetStatus(
                                exception.what(),
                                true);
                        }
                    }
                    ImGui::EndDisabled();
                }

                // 現在読み込まれているGame Module
                ImGui::BeginDisabled(m_playing);
                if (auto* module =
                        GameModuleHost::Current();
                    module != nullptr)
                {
                    if (ImGui::Button(
                            "Moduleを再読み込み",
                            ImVec2{ -1.0f, 0.0f }))
                    {
                        if (module->Reload())
                        {
                            SetStatus(
                                "Game Moduleを再読み込みしました");
                        }
                        else
                        {
                            SetStatus(
                                module->LastError(),
                                true);
                        }
                    }
                    ImGui::PushStyleColor(
                        ImGuiCol_Text,
                        ImGui::GetStyleColorVec4(
                            ImGuiCol_TextDisabled));
                    ImGui::TextWrapped(
                        "Module: %s",
                        module->IsLoaded()
                            ? module->ModuleName().c_str()
                            : "未読み込み");
                    ImGui::TextWrapped(
                        "DLLを再ビルドすると自動でHot Reloadします");
                    ImGui::PopStyleColor();
                    if (!module->LastError().empty())
                    {
                        ImGui::TextWrapped(
                            "Moduleエラー: %s",
                            module->LastError().c_str());
                    }
                }
            }
            // 現在編集するTransform Animator
            else if (auto* animator =
                dynamic_cast<TransformAnimatorComponent*>(
                    component.get()))
            {
                // Animation Clipのパス
                const auto clipPath =
                    PathToUtf8(animator->ClipPath());
                // Animator Controllerのパス
                const auto controllerPath =
                    PathToUtf8(
                        animator->ControllerPath());
                ImGui::TextWrapped(
                    "Animation Clip: %s",
                    clipPath.empty()
                        ? "（未設定）"
                        : clipPath.c_str());
                ImGui::TextWrapped(
                    "Animator Controller: %s",
                    controllerPath.empty()
                        ? "（未設定）"
                        : controllerPath.c_str());
                ImGui::TextDisabled(
                    ".animation.jsonまたは.animator.jsonをドロップできます");
                ImGui::Button(
                    "Animationアセットドロップ領域",
                    ImVec2{ -1.0f, 0.0f });

                if (ImGui::BeginDragDropTarget())
                {
                    // ドロップしたアセット情報
                    if (const ImGuiPayload* payload =
                        ImGui::AcceptDragDropPayload(
                            AssetPayload))
                    {
                        // ドロップしたAnimationまたはControllerのパス
                        const auto droppedPath =
                            PathFromUtf8(
                                static_cast<const char*>(
                                    payload->Data));
                        if (!IsAnimationAsset(droppedPath)
                            && !IsAnimatorControllerAsset(
                                droppedPath))
                        {
                            SetStatus(
                                "Animation ClipまたはAnimator Controllerをドロップしてください",
                                true);
                        }
                        else
                        {
                            try
                            {
                                if (IsAnimatorControllerAsset(
                                        droppedPath))
                                {
                                    static_cast<void>(
                                        m_graphics.Assets().
                                            LoadAnimatorController(
                                                droppedPath));
                                    animator->SetControllerPath(
                                        droppedPath);
                                }
                                else
                                {
                                    static_cast<void>(
                                        m_graphics.Assets().
                                            LoadAnimationClip(
                                                droppedPath));
                                    animator->SetClipPath(
                                        droppedPath);
                                }
                                RecordHistory();
                                SetStatus(
                                    "Animationアセットを割り当てました");
                            }
                            // 失敗原因の詳細
                            catch (const std::exception& exception)
                            {
                                SetStatus(
                                    exception.what(),
                                    true);
                            }
                        }
                    }
                    ImGui::EndDragDropTarget();
                }

                ImGui::BeginDisabled(
                    clipPath.empty());
                if (ImGui::Button(
                    "Clipを再読み込み"))
                {
                    try
                    {
                        animator->ReloadClip();
                        SetStatus(
                            "Animation Clipを再読み込みしました");
                    }
                    // 失敗原因の詳細
                    catch (const std::exception& exception)
                    {
                        SetStatus(
                            exception.what(),
                            true);
                    }
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                ImGui::BeginDisabled(
                    controllerPath.empty());
                if (ImGui::Button(
                    "Controllerを再読み込み"))
                {
                    try
                    {
                        animator->ReloadController();
                        SetStatus(
                            "Animator Controllerを再読み込みしました");
                    }
                    // 失敗原因の詳細
                    catch (const std::exception& exception)
                    {
                        SetStatus(
                            exception.what(),
                            true);
                    }
                }
                ImGui::EndDisabled();

                if (!controllerPath.empty())
                {
                    ImGui::Text(
                        "現在State: %s%s",
                        animator->CurrentState().empty()
                            ? "（初期化待ち）"
                            : animator->CurrentState().c_str(),
                        animator->IsTransitioning()
                            ? "（遷移中）"
                            : "");
                    ImGui::TextDisabled(
                        "Controller使用中はState側のClip／Loopを使用します");
                }
                else if (clipPath.empty())
                {
                    if (ImGui::Button(
                        "新規Animation Clipを作成..."))
                    {
                        CreateAnimationClipForSelected();
                    }
                }
                else
                {
                    if (ImGui::Button(
                        "Timelineを開く"))
                    {
                        OpenAnimationTimeline();
                    }
                    ImGui::SameLine();
                    if (ImGui::Button(
                        "別の新規Clip..."))
                    {
                        CreateAnimationClipForSelected();
                    }
                }

                // 移動またはアニメーション速度
                float speed = animator->Speed();
                if (ImGui::DragFloat(
                    "再生速度",
                    &speed,
                    0.05f,
                    0.01f,
                    100.0f,
                    "%.2fx"))
                {
                    try
                    {
                        animator->SetSpeed(speed);
                    }
                    // 失敗原因の詳細
                    catch (const std::exception& exception)
                    {
                        SetStatus(exception.what(), true);
                    }
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 音声またはAnimationを繰り返すか
                bool loop = animator->Loop();
                ImGui::BeginDisabled(
                    !controllerPath.empty());
                if (ImGui::Checkbox("ループ", &loop))
                {
                    animator->SetLoop(loop);
                    RecordHistory();
                }
                ImGui::EndDisabled();
                // 起動時に自動再生するか
                bool playOnStart =
                    animator->PlayOnStart();
                if (ImGui::Checkbox(
                    "Play開始時に再生",
                    &playOnStart))
                {
                    animator->SetPlayOnStart(
                        playOnStart);
                    RecordHistory();
                }

                // Animation Clipの長さ
                const float duration =
                    animator->Duration();
                ImGui::Text(
                    "長さ: %.2f秒 / Keyframe: %zu",
                    duration,
                    animator->KeyframeCount());
                if (duration > 0.0f)
                {
                    // プレビュー時刻
                    float previewTime =
                        animator->Time();
                    if (ImGui::SliderFloat(
                        "プレビュー時刻",
                        &previewTime,
                        0.0f,
                        duration,
                        "%.2f秒"))
                    {
                        animator->SetTime(
                            previewTime);
                    }
                    if (ImGui::Button("先頭へ戻す"))
                    {
                        animator->SetTime(0.0f);
                    }
                    ImGui::TextDisabled(
                        "Play中はクリップが自動再生されます");
                }
            }
            // 現在編集するInput Mover
            else if (auto* inputMover =
                dynamic_cast<InputMoverComponent*>(
                    component.get()))
            {
                // 横移動Actionの入力欄
                std::array<char, 96> horizontalAction{};
                strncpy_s(
                    horizontalAction.data(),
                    horizontalAction.size(),
                    inputMover->HorizontalAction().c_str(),
                    _TRUNCATE);
                if (ImGui::InputText(
                    "横移動Action",
                    horizontalAction.data(),
                    horizontalAction.size()))
                {
                    try
                    {
                        inputMover->SetHorizontalAction(
                            horizontalAction.data());
                    }
                    // 失敗原因の詳細
                    catch (const std::exception& exception)
                    {
                        SetStatus(exception.what(), true);
                    }
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 縦移動Actionの入力欄
                std::array<char, 96> verticalAction{};
                strncpy_s(
                    verticalAction.data(),
                    verticalAction.size(),
                    inputMover->VerticalAction().c_str(),
                    _TRUNCATE);
                if (ImGui::InputText(
                    "縦移動Action",
                    verticalAction.data(),
                    verticalAction.size()))
                {
                    try
                    {
                        inputMover->SetVerticalAction(
                            verticalAction.data());
                    }
                    // 失敗原因の詳細
                    catch (const std::exception& exception)
                    {
                        SetStatus(exception.what(), true);
                    }
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 移動またはアニメーション速度
                float speed = inputMover->Speed();
                if (ImGui::DragFloat(
                    "移動速度",
                    &speed,
                    0.1f,
                    0.0f,
                    1000.0f,
                    "%.2f"))
                {
                    inputMover->SetSpeed(speed);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }
                ImGui::TextDisabled(
                    "既定: WASD またはゲームパッド左Stick");
            }
            // 現在編集するCharacter Controller
            else if (auto* controller =
                dynamic_cast<CharacterControllerComponent*>(
                    component.get()))
            {
                // ColliderまたはCharacter Controllerの半径
                float radius = controller->Radius();
                if (ImGui::DragFloat(
                    "半径", &radius, 0.01f, 0.05f, 100.0f, "%.2f"))
                {
                    controller->SetRadius(radius);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();

                // ColliderまたはControllerの高さ
                float height = controller->Height();
                if (ImGui::DragFloat(
                    "高さ", &height, 0.02f, 0.1f, 1000.0f, "%.2f"))
                {
                    controller->SetHeight(height);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();

                // Character Controllerの移動速度
                float moveSpeed = controller->MoveSpeed();
                if (ImGui::DragFloat(
                    "移動速度", &moveSpeed, 0.1f, 0.0f, 1000.0f, "%.2f"))
                {
                    controller->SetMoveSpeed(moveSpeed);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();

                // ParticleまたはControllerの重力
                float gravity = controller->Gravity();
                if (ImGui::DragFloat(
                    "重力", &gravity, 0.1f, 0.0f, 1000.0f, "%.2f"))
                {
                    controller->SetGravity(gravity);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();

                // Character Controllerのジャンプ速度
                float jumpSpeed = controller->JumpSpeed();
                if (ImGui::DragFloat(
                    "ジャンプ速度",
                    &jumpSpeed,
                    0.1f,
                    0.0f,
                    1000.0f,
                    "%.2f"))
                {
                    controller->SetJumpSpeed(jumpSpeed);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();

                // Character Controllerが越えられる段差
                float stepOffset = controller->StepOffset();
                if (ImGui::DragFloat(
                    "登れる段差",
                    &stepOffset,
                    0.01f,
                    0.0f,
                    controller->Height(),
                    "%.2f"))
                {
                    controller->SetStepOffset(stepOffset);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();

                // ColliderのSkin Width
                float skinWidth = controller->SkinWidth();
                if (ImGui::DragFloat(
                    "Skin Width",
                    &skinWidth,
                    0.001f,
                    0.001f,
                    controller->Radius() * 0.5f,
                    "%.3f"))
                {
                    controller->SetSkinWidth(skinWidth);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) RecordHistory();

                // Colliderの衝突レイヤー
                std::uint32_t layer =
                    controller->Layer();
                if (DrawCollisionLayerCombo(
                    "Layer",
                    m_projectSettings.physics.layerNames,
                    layer))
                {
                    controller->SetLayer(layer);
                    RecordHistory();
                }

                // Colliderの衝突マスク
                std::uint32_t mask =
                    controller->CollisionMask();
                if (DrawCollisionMaskCombo(
                    "Collision Mask",
                    m_projectSettings.physics.layerNames,
                    mask))
                {
                    controller->SetCollisionMask(mask);
                    RecordHistory();
                }

                // 入力Actionを使用するか
                bool useInput = controller->UseInput();
                if (ImGui::Checkbox(
                    "入力アクションを使用",
                    &useInput))
                {
                    controller->SetUseInput(useInput);
                    RecordHistory();
                }

                // Action名を編集します(label: 欄名, current: 現在値, setter: 保存処理)。
                const auto drawAction =
                    [this](
                        const char* label,
                        const std::string& current,
                        auto&& setter)
                    {
                        // TextまたはAction名の入力
                        std::array<char, 96> text{};
                        strncpy_s(
                            text.data(),
                            text.size(),
                            current.c_str(),
                            _TRUNCATE);
                        if (ImGui::InputText(
                            label,
                            text.data(),
                            text.size()))
                        {
                            try
                            {
                                setter(std::string(text.data()));
                            }
                            // 失敗原因の詳細
                            catch (const std::exception& exception)
                            {
                                SetStatus(exception.what(), true);
                            }
                        }
                        if (ImGui::IsItemDeactivatedAfterEdit())
                        {
                            RecordHistory();
                        }
                    };
                drawAction(
                    "横移動 Action",
                    controller->HorizontalAction(),
                    [controller](std::string value)
                    {
                        controller->SetHorizontalAction(
                            std::move(value));
                    });
                drawAction(
                    "前後移動 Action",
                    controller->VerticalAction(),
                    [controller](std::string value)
                    {
                        controller->SetVerticalAction(
                            std::move(value));
                    });
                drawAction(
                    "ジャンプ Action",
                    controller->JumpAction(),
                    [controller](std::string value)
                    {
                        controller->SetJumpAction(
                            std::move(value));
                    });

                ImGui::Text(
                    "接地: %s  垂直速度: %.2f",
                    controller->IsGrounded()
                        ? "はい"
                        : "いいえ",
                    controller->VerticalVelocity());
                ImGui::TextDisabled(
                    "Transform の位置が足元になります");
            }
            else if (auto* rigidbody = dynamic_cast<RigidbodyComponent*>(component.get()))
            {
                // Rigidbody質量
                float mass = rigidbody->Mass();
                if (ImGui::DragFloat(
                    "質量",
                    &mass,
                    0.05f,
                    0.0001f,
                    100000.0f,
                    "%.3f"))
                {
                    rigidbody->SetMass(mass);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // RotatorまたはRigidbodyの速度
                auto velocity = rigidbody->Velocity();
                if (ImGui::DragFloat3("速度", &velocity.x, 0.01f))
                {
                    rigidbody->SetVelocity(velocity);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 角速度
                auto angularVelocity =
                    rigidbody->AngularVelocity();
                if (ImGui::DragFloat3(
                    "角速度 (rad/s)",
                    &angularVelocity.x, 0.01f))
                {
                    rigidbody->SetAngularVelocity(
                        angularVelocity);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // ローカル重心
                auto centerOfMass =
                    rigidbody->CenterOfMass();
                if (ImGui::DragFloat3(
                    "重心 (ローカル)",
                    &centerOfMass.x, 0.01f))
                {
                    rigidbody->SetCenterOfMass(
                        centerOfMass);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 並進速度の抵抗
                float linearDrag =
                    rigidbody->LinearDrag();
                if (ImGui::DragFloat(
                    "移動抵抗",
                    &linearDrag,
                    0.01f,
                    0.0f,
                    1000.0f,
                    "%.3f"))
                {
                    rigidbody->SetLinearDrag(
                        linearDrag);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 角速度の抵抗
                float angularDrag =
                    rigidbody->AngularDrag();
                if (ImGui::DragFloat(
                    "回転抵抗",
                    &angularDrag,
                    0.01f,
                    0.0f,
                    1000.0f,
                    "%.3f"))
                {
                    rigidbody->SetAngularDrag(
                        angularDrag);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // Rigidbodyへ重力を加えるか
                bool useGravity = rigidbody->UsesGravity();
                if (ImGui::Checkbox("重力を使用", &useGravity))
                {
                    rigidbody->SetUseGravity(useGravity);
                    RecordHistory();
                }

                // Rigidbodyをキネマティックにするか
                bool kinematic = rigidbody->IsKinematic();
                if (ImGui::Checkbox("キネマティック", &kinematic))
                {
                    rigidbody->SetKinematic(kinematic);
                    RecordHistory();
                }

                ImGui::Text(
                    "物理状態: %s",
                    rigidbody->IsSleeping()
                        ? "Sleep"
                        : "Awake");
                ImGui::BeginDisabled(kinematic);
                if (rigidbody->IsSleeping())
                {
                    if (ImGui::Button("起こす"))
                    {
                        rigidbody->WakeUp();
                    }
                }
                else if (ImGui::Button("休止させる"))
                {
                    rigidbody->Sleep();
                }
                ImGui::EndDisabled();

                // Rigidbodyの軸固定設定
                auto constraints =
                    rigidbody->Constraints();
                ImGui::SeparatorText("回転の固定");
                // 軸固定設定が変わったか
                bool constraintsChanged{};
                constraintsChanged |= ImGui::Checkbox(
                    "X 軸",
                    &constraints.freezeRotationX);
                ImGui::SameLine();
                constraintsChanged |= ImGui::Checkbox(
                    "Y 軸",
                    &constraints.freezeRotationY);
                ImGui::SameLine();
                constraintsChanged |= ImGui::Checkbox(
                    "Z 軸",
                    &constraints.freezeRotationZ);
                ImGui::SeparatorText("位置の固定");
                constraintsChanged |= ImGui::Checkbox(
                    "X 位置",
                    &constraints.freezePositionX);
                ImGui::SameLine();
                constraintsChanged |= ImGui::Checkbox(
                    "Y 位置",
                    &constraints.freezePositionY);
                ImGui::SameLine();
                constraintsChanged |= ImGui::Checkbox(
                    "Z 位置",
                    &constraints.freezePositionZ);
                ImGui::TextDisabled(
                    "2DゲームはZ位置＋X/Y回転の固定を推奨");
                if (constraintsChanged)
                {
                    rigidbody->SetConstraints(
                        constraints);
                    RecordHistory();
                }

                // 衝突検出方式
                int collisionDetection =
                    rigidbody->CollisionDetection()
                        == CollisionDetectionMode::Continuous
                    ? 1
                    : 0;
                // 衝突検出方式の候補
                const char* collisionModes[] = {
                    "Discrete",
                    "Continuous (CCD)"
                };
                if (ImGui::Combo(
                    "衝突検出",
                    &collisionDetection,
                    collisionModes,
                    std::size(collisionModes)))
                {
                    rigidbody->SetCollisionDetection(
                        collisionDetection == 1
                            ? CollisionDetectionMode::Continuous
                            : CollisionDetectionMode::Discrete);
                    RecordHistory();
                }
                // Rigidbodyの描画補間を使うか
                bool interpolate =
                    rigidbody->Interpolates();
                if (ImGui::Checkbox(
                        "描画を補間",
                        &interpolate))
                {
                    rigidbody->SetInterpolate(
                        interpolate);
                    RecordHistory();
                }
                ImGui::TextDisabled(
                    "高速物体はContinuous、滑らかな表示には描画補間を使用");
            }
            // 現在編集するJoint
            else if (auto* joint =
                dynamic_cast<JointComponent*>(component.get()))
            {
                // Jointの種類
                int jointType =
                    static_cast<int>(joint->Type());
                // Joint種類の候補
                const char* jointTypes[] = {
                    "Fixed（固定）",
                    "Hinge（ヒンジ）",
                    "Spring（スプリング）"
                };
                if (ImGui::Combo(
                    "種類",
                    &jointType,
                    jointTypes,
                    std::size(jointTypes)))
                {
                    joint->SetType(
                        static_cast<JointType>(jointType));
                    RecordHistory();
                }

                // Joint接続先GameObject
                const auto* connected =
                    m_scene.FindGameObject(
                        joint->ConnectedBodyId());
                // 接続先の表示名
                std::string connectedPreview =
                    connected != nullptr
                    ? connected->Name()
                    : "未設定";
                if (ImGui::BeginCombo(
                    "接続先",
                    connectedPreview.c_str()))
                {
                    if (ImGui::Selectable(
                        "未設定",
                        joint->ConnectedBodyId() == 0))
                    {
                        joint->SetConnectedBodyId(0);
                        RecordHistory();
                    }
                    // GameObjectまたはアセット候補
                    for (const auto& candidate :
                        m_scene.GameObjects())
                    {
                        if (candidate.get() == selected)
                        {
                            continue;
                        }
                        // 入力欄またはUI要素の表示名
                        std::string label =
                            candidate->Name()
                            + " (ID "
                            + std::to_string(candidate->Id())
                            + ")";
                        if (ImGui::Selectable(
                            label.c_str(),
                            joint->ConnectedBodyId()
                                == candidate->Id()))
                        {
                            joint->SetConnectedBodyId(
                                candidate->Id());
                            RecordHistory();
                        }
                    }
                    ImGui::EndCombo();
                }

                // Jointのローカル接続位置
                auto anchor = joint->Anchor();
                if (ImGui::DragFloat3(
                    "アンカー",
                    &anchor.x, 0.01f))
                {
                    joint->SetAnchor(anchor);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // 接続先のローカル位置
                auto connectedAnchor =
                    joint->ConnectedAnchor();
                if (ImGui::DragFloat3(
                    "接続先アンカー",
                    &connectedAnchor.x, 0.01f))
                {
                    joint->SetConnectedAnchor(
                        connectedAnchor);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                if (joint->Type() == JointType::Hinge)
                {
                    // Billboardの前向き
                    auto axis = joint->Axis();
                    if (ImGui::DragFloat3(
                        "回転軸",
                        &axis.x, 0.01f))
                    {
                        joint->SetAxis(axis);
                    }
                    if (ImGui::IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }

                    // Hinge角度制限を使うか
                    bool useLimits =
                        joint->UseLimits();
                    if (ImGui::Checkbox(
                        "角度制限を使用",
                        &useLimits))
                    {
                        joint->SetUseLimits(
                            useLimits);
                        RecordHistory();
                    }
                    if (useLimits)
                    {
                        // Hinge角度制限
                        auto limits =
                            joint->Limits();
                        if (ImGui::DragFloat(
                            "最小角度",
                            &limits
                                .minimumAngleDegrees,
                            1.0f,
                            -360.0f,
                            360.0f,
                            "%.1f°"))
                        {
                            joint->SetLimits(limits);
                        }
                        if (ImGui::
                            IsItemDeactivatedAfterEdit())
                        {
                            RecordHistory();
                        }
                        limits = joint->Limits();
                        if (ImGui::DragFloat(
                            "最大角度",
                            &limits
                                .maximumAngleDegrees,
                            1.0f,
                            -360.0f,
                            360.0f,
                            "%.1f°"))
                        {
                            joint->SetLimits(limits);
                        }
                        if (ImGui::
                            IsItemDeactivatedAfterEdit())
                        {
                            RecordHistory();
                        }
                    }

                    // Hinge Motorを使うか
                    bool useMotor =
                        joint->UseMotor();
                    if (ImGui::Checkbox(
                        "モーターを使用",
                        &useMotor))
                    {
                        joint->SetUseMotor(
                            useMotor);
                        RecordHistory();
                    }
                    if (useMotor)
                    {
                        // Hinge Motorの設定
                        auto motor =
                            joint->Motor();
                        if (ImGui::DragFloat(
                            "目標角速度",
                            &motor
                                .targetVelocityDegrees,
                            1.0f,
                            -100000.0f,
                            100000.0f,
                            "%.1f°/s"))
                        {
                            joint->SetMotor(motor);
                        }
                        if (ImGui::
                            IsItemDeactivatedAfterEdit())
                        {
                            RecordHistory();
                        }
                        motor = joint->Motor();
                        if (ImGui::DragFloat(
                            "最大トルク",
                            &motor.maximumTorque,
                            0.1f,
                            0.0f,
                            100000.0f,
                            "%.2f"))
                        {
                            joint->SetMotor(motor);
                        }
                        if (ImGui::
                            IsItemDeactivatedAfterEdit())
                        {
                            RecordHistory();
                        }
                    }
                    ImGui::TextDisabled(
                        "初期姿勢を 0° として回転します");
                }
                else if (joint->Type() == JointType::Spring)
                {
                    // Spring Jointの自然長
                    float restLength =
                        joint->RestLength();
                    if (ImGui::DragFloat(
                        "自然長",
                        &restLength,
                        0.05f,
                        0.0f,
                        10000.0f))
                    {
                        joint->SetRestLength(
                            restLength);
                    }
                    if (ImGui::IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }

                    // Spring Jointの強さ
                    float stiffness =
                        joint->Stiffness();
                    if (ImGui::DragFloat(
                        "強さ",
                        &stiffness,
                        0.1f,
                        0.0f,
                        10000.0f))
                    {
                        joint->SetStiffness(stiffness);
                    }
                    if (ImGui::IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }

                    // Spring Jointの減衰
                    float damping = joint->Damping();
                    if (ImGui::DragFloat(
                        "減衰",
                        &damping,
                        0.1f,
                        0.0f,
                        10000.0f))
                    {
                        joint->SetDamping(damping);
                    }
                    if (ImGui::IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }
                }

                // 接続した物体同士を衝突させるか
                bool collideConnected =
                    joint->CollideConnected();
                if (ImGui::Checkbox(
                    "接続した物体同士を衝突",
                    &collideConnected))
                {
                    joint->SetCollideConnected(
                        collideConnected);
                    RecordHistory();
                }
            }
            // 現在編集するLOD Group
            else if (auto* lodGroup =
                dynamic_cast<LODGroupComponent*>(
                    component.get()))
            {
                // 全LODを非表示にする距離
                float cullDistance =
                    lodGroup->CullDistance();
                if (ImGui::DragFloat(
                    "完全に非表示にする距離",
                    &cullDistance,
                    1.0f,
                    0.0f,
                    100000.0f))
                {
                    lodGroup->SetCullDistance(
                        cullDistance);
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    RecordHistory();
                }

                // LOD設定の編集中コピー
                auto levels = lodGroup->Levels();
                // ループ後に削除するLOD番号
                std::optional<std::size_t>
                    removeLevel;
                // 現在処理する項目の添字
                for (std::size_t index{};
                    index < levels.size();
                    ++index)
                {
                    ImGui::PushID(
                        static_cast<int>(index));
                    ImGui::SeparatorText(
                        ("LOD "
                            + std::to_string(index)).
                            c_str());
                    if (ImGui::DragFloat(
                        "最大距離",
                        &levels[index].
                            maximumDistance,
                        1.0f,
                        0.0f,
                        100000.0f))
                    {
                        lodGroup->SetLevels(
                            levels);
                    }
                    if (ImGui::IsItemDeactivatedAfterEdit())
                    {
                        RecordHistory();
                    }

                    // LODが参照するGameObject
                    const auto* target =
                        m_scene.FindGameObject(
                            levels[index].
                                targetId);
                    // 選択中のGameObject名
                    const std::string preview =
                        target != nullptr
                        ? target->Name()
                        : "未設定";
                    if (ImGui::BeginCombo(
                        "表示するGameObject",
                        preview.c_str()))
                    {
                        if (ImGui::Selectable(
                            "未設定",
                            levels[index].
                                targetId == 0))
                        {
                            levels[index].
                                targetId = 0;
                            lodGroup->SetLevels(
                                levels);
                            RecordHistory();
                        }
                        // GameObjectまたはアセット候補
                        for (const auto& candidate :
                            m_scene.GameObjects())
                        {
                            // 入力欄またはUI要素の表示名
                            const std::string label =
                                candidate->Name()
                                + " (ID "
                                + std::to_string(
                                    candidate->Id())
                                + ")";
                            if (ImGui::Selectable(
                                label.c_str(),
                                levels[index].
                                    targetId
                                    == candidate->
                                        Id()))
                            {
                                levels[index].
                                    targetId =
                                        candidate->
                                            Id();
                                lodGroup->SetLevels(
                                    levels);
                                RecordHistory();
                            }
                        }
                        ImGui::EndCombo();
                    }
                    if (ImGui::Button(
                        "このLODを削除"))
                    {
                        removeLevel = index;
                    }
                    ImGui::PopID();
                }
                if (removeLevel)
                {
                    lodGroup->RemoveLevel(
                        *removeLevel);
                    RecordHistory();
                }
                ImGui::BeginDisabled(
                    levels.size() >= 8);
                if (ImGui::Button(
                    "LODレベルを追加"))
                {
                    // 追加LODの最大距離
                    const float distance =
                        levels.empty()
                        ? 25.0f
                        : levels.back().
                            maximumDistance
                            + 25.0f;
                    lodGroup->AddLevel({
                        distance,
                        0
                    });
                    RecordHistory();
                }
                ImGui::EndDisabled();
                ImGui::TextDisabled(
                    "各LOD用の子GameObjectを指定します");
            }

            ImGui::PopID();
        }

        if (componentToRemove != nullptr)
        {
            m_scene.RemoveComponent(*selected, *componentToRemove);
            RecordHistory();
            SetStatus("コンポーネントを削除しました");
        }
        else if (pendingComponentReorder.requested
            && pendingComponentReorder.moved != nullptr
            && pendingComponentReorder.reference != nullptr)
        {
            // ReorderComponentは両方が自分のコンポーネントでなければfalseを返すので、そのまま渡して構いません。
            if (selected->ReorderComponent(
                    *pendingComponentReorder.moved,
                    *pendingComponentReorder.reference,
                    pendingComponentReorder.insertAfter))
            {
                RecordHistory();
                SetStatus("コンポーネントの並びを変更しました");
            }
        }

        DrawAddComponent(*selected);

        ImGui::EndDisabled();
        ImGui::End();
    }

    void EditorLayer::DrawAddComponent(GameObject& gameObject)
    {
        // Component追加検索の入力値を保持します。
        static std::array<char, 128> componentSearch{};
        // 前回選択したカテゴリを保持します。
        static std::size_t componentCategoryIndex = 0;
        // 追加できるComponentカテゴリを並べます。
        static constexpr std::array<std::string_view, 9>
            componentCategories{
                "All Categories",
                "Rendering",
                "Physics",
                "Navigation",
                "Animation",
                "Audio",
                "UI",
                "Gameplay",
                "Scripts"
            };

        ImGui::Separator();
        // メニューから開く要求があったか
        const bool openFromMenu = m_addComponentPickerRequested;
        m_addComponentPickerRequested = false;
        if (ImGui::Button(
                "コンポーネントを追加",
                ImVec2{ -1.0f, 0.0f })
            || openFromMenu)
        {
            componentSearch.fill('\0');
            componentCategoryIndex = 0;
            ImGui::OpenPopup("AddComponentPopup");
        }
        if (!m_playing && ImGui::BeginDragDropTarget())
        {
            // ドロップしたScript情報
            if (const ImGuiPayload* payload =
                    ImGui::AcceptDragDropPayload(AssetPayload))
            {
                // ドロップしたScriptのアセットパス
                const auto asset = PathFromUtf8(
                    static_cast<const char*>(payload->Data));
                if (IsCppScriptAsset(asset))
                {
                    QueueCppScriptAttachment(
                        gameObject,
                        asset);
                }
            }
            ImGui::EndDragDropTarget();
        }

        ImGui::SetNextWindowSizeConstraints(
            ImVec2{ 360.0f, 0.0f },
            ImVec2{ 520.0f, 520.0f });
        if (!ImGui::BeginPopup("AddComponentPopup"))
        {
            return;
        }

        if (ImGui::IsWindowAppearing())
        {
            ImGui::SetKeyboardFocusHere();
        }
        // カテゴリ選択欄の幅
        const float categoryWidth = 145.0f;
        ImGui::SetNextItemWidth(
            std::max(
                120.0f,
                ImGui::GetContentRegionAvail().x
                    - categoryWidth
                    - ImGui::GetStyle().ItemSpacing.x));
        ImGui::InputTextWithHint(
            "##ComponentSearch",
            "Search components...",
            componentSearch.data(),
            componentSearch.size());
        ImGui::SameLine();
        ImGui::SetNextItemWidth(categoryWidth);
        if (ImGui::BeginCombo(
                "##ComponentCategory",
                componentCategories[componentCategoryIndex].data()))
        {
            // カテゴリ候補の添字
            for (std::size_t index = 0;
                 index < componentCategories.size();
                 ++index)
            {
                // 現在のカテゴリ候補か
                const bool selected =
                    componentCategoryIndex == index;
                if (ImGui::Selectable(
                        componentCategories[index].data(),
                        selected))
                {
                    componentCategoryIndex = index;
                }
                if (selected)
                {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        ImGui::Separator();

        // 小文字化した検索語
        const std::string loweredSearch =
            Lowercase(componentSearch.data());
        // 検索語を表示名に含むか調べます(name: Component名)。
        const auto matchesName =
            [&loweredSearch](const std::string_view name)
            {
                return loweredSearch.empty()
                    || Lowercase(std::string{ name }).find(
                        loweredSearch) != std::string::npos;
            };
        // 選択カテゴリに一致するか調べます(category: Componentカテゴリ)。
        const auto matchesCategory =
            [](const std::string_view category)
            {
                return componentCategoryIndex == 0
                    || componentCategories[componentCategoryIndex]
                        == category;
            };
        // 検索条件に合う候補数
        std::size_t visibleComponentCount = 0;
        // 検索とカテゴリに合う候補だけ数えます(name: 表示名, category: 分類名)。
        const auto showComponent =
            [&matchesName,
             &matchesCategory,
             &visibleComponentCount](
                const std::string_view name,
                const std::string_view category)
            {
                // 名前とカテゴリに一致する候補か
                const bool visible =
                    matchesCategory(category)
                    && matchesName(name);
                visibleComponentCount += visible ? 1u : 0u;
                return visible;
            };

        // 未検索時にカテゴリ見出しを表示するか
        const bool showCategoryHeaders =
            loweredSearch.empty()
            && componentCategoryIndex == 0;
        // 必要ならカテゴリ見出しと字下げを開始します(label: 見出し名)。
        const auto beginCategorySection =
            [showCategoryHeaders](const char* label)
            {
                if (!showCategoryHeaders)
                {
                    return true;
                }
                // カテゴリ見出しの開閉状態
                const bool open = ImGui::CollapsingHeader(label);
                if (open)
                {
                    ImGui::Indent();
                }
                return open;
            };
        // カテゴリ見出しを使う場合に字下げを戻します。
        const auto endCategorySection =
            [showCategoryHeaders]()
            {
                if (showCategoryHeaders)
                {
                    ImGui::Unindent();
                }
            };

        // Cameraを既に追加済みか
        const bool hasCamera = gameObject.GetComponent<CameraComponent>() != nullptr;
        // Directional Lightを追加済みか
        const bool hasDirectionalLight =
            gameObject.GetComponent<
                DirectionalLightComponent>() != nullptr;
        // Point Lightを追加済みか
        const bool hasPointLight =
            gameObject.GetComponent<PointLightComponent>() != nullptr;
        // Spot Lightを追加済みか
        const bool hasSpotLight =
            gameObject.GetComponent<SpotLightComponent>() != nullptr;
        // 2D Lightを追加済みか
        const bool hasLight2D =
            gameObject.GetComponent<Light2DComponent>() != nullptr;
        // Box Collider 2Dを追加済みか
        const bool hasCollider2D =
            gameObject.GetComponent<BoxCollider2DComponent>() != nullptr;
        // Circle Collider 2Dを追加済みか
        const bool hasCircleCollider2D =
            gameObject.GetComponent<
                CircleCollider2DComponent>() != nullptr;
        // Polygon Collider 2Dを追加済みか
        const bool hasPolygonCollider2D =
            gameObject.GetComponent<
                PolygonCollider2DComponent>() != nullptr;
        // Box Collider 3Dを追加済みか
        const bool hasCollider3D =
            gameObject.GetComponent<BoxCollider3DComponent>() != nullptr;
        // Capsule Collider 3Dを追加済みか
        const bool hasCapsuleCollider3D =
            gameObject.GetComponent<
                CapsuleCollider3DComponent>() != nullptr;
        // Sphere Collider 3Dを追加済みか
        const bool hasSphereCollider3D =
            gameObject.GetComponent<
                SphereCollider3DComponent>() != nullptr;
        // 凸包Colliderを追加済みか
        const bool hasHullCollider3D =
            gameObject.GetComponent<
                ConvexHullCollider3DComponent>() != nullptr;
        // Mesh Colliderを追加済みか
        const bool hasMeshCollider3D =
            gameObject.GetComponent<
                MeshCollider3DComponent>() != nullptr;
        // NavMeshを追加済みか
        const bool hasNavMesh =
            gameObject.GetComponent<
                NavMeshComponent>() != nullptr;
        // NavMesh Agentを追加済みか
        const bool hasNavMeshAgent =
            gameObject.GetComponent<
                NavMeshAgentComponent>() != nullptr;
        // Mesh Rendererを追加済みか
        const bool hasMesh = gameObject.GetComponent<MeshRendererComponent>() != nullptr;
        // Model Rendererを追加済みか
        const bool hasModel = gameObject.GetComponent<ModelRendererComponent>() != nullptr;
        // Sprite Rendererを追加済みか
        const bool hasSprite = gameObject.GetComponent<SpriteRendererComponent>() != nullptr;
        // Sprite Maskを追加済みか
        const bool hasSpriteMask =
            gameObject.GetComponent<
                SpriteMaskComponent>() != nullptr;
        // 描画カリングを追加済みか
        const bool hasRenderCulling =
            gameObject.GetComponent<
                RenderCullingComponent>() != nullptr;
        // Reflection Probeを追加済みか
        const bool hasReflectionProbe =
            gameObject.GetComponent<
                ReflectionProbeComponent>() != nullptr;
        // Sprite Animatorを追加済みか
        const bool hasSpriteAnimator =
            gameObject.GetComponent<
                SpriteAnimatorComponent>() != nullptr;
        // Tilemapを追加済みか
        const bool hasTilemap =
            gameObject.GetComponent<
                TilemapComponent>() != nullptr;
        // Parallax Layerを追加済みか
        const bool hasParallaxLayer =
            gameObject.GetComponent<
                ParallaxLayerComponent>() != nullptr;
        // Particle Systemを追加済みか
        const bool hasParticles =
            gameObject.GetComponent<
                ParticleSystemComponent>() != nullptr;
        // 2D Particleを追加済みか
        const bool hasSpriteParticles2D =
            gameObject.GetComponent<
                SpriteParticles2DComponent>() != nullptr;
        // UI Canvasを追加済みか
        const bool hasUICanvas =
            gameObject.GetComponent<
                UICanvasComponent>() != nullptr;
        // UI Rect Transformを追加済みか
        const bool hasUIRect =
            gameObject.GetComponent<
                UIRectTransformComponent>() != nullptr;
        // UI Buttonを追加済みか
        const bool hasUIButton =
            gameObject.GetComponent<
                UIButtonComponent>() != nullptr;
        // UI Imageを追加済みか
        const bool hasUIImage =
            gameObject.GetComponent<
                UIImageComponent>() != nullptr;
        // UI Toggleを追加済みか
        const bool hasUIToggle =
            gameObject.GetComponent<
                UIToggleComponent>() != nullptr;
        // UI Sliderを追加済みか
        const bool hasUISlider =
            gameObject.GetComponent<
                UISliderComponent>() != nullptr;
        // UI Input Fieldを追加済みか
        const bool hasUIInputField =
            gameObject.GetComponent<
                UIInputFieldComponent>() != nullptr;
        // UI Layout Groupを追加済みか
        const bool hasUILayoutGroup =
            gameObject.GetComponent<
                UILayoutGroupComponent>() != nullptr;
        // UI Scroll Viewを追加済みか
        const bool hasUIScrollView =
            gameObject.GetComponent<
                UIScrollViewComponent>() != nullptr;
        // Text Rendererを追加済みか
        const bool hasText = gameObject.GetComponent<TextRendererComponent>() != nullptr;
        // Audio Listenerを追加済みか
        const bool hasAudioListener =
            gameObject.GetComponent<
                AudioListenerComponent>() != nullptr;
        // Audio Sourceを追加済みか
        const bool hasAudio = gameObject.GetComponent<AudioSourceComponent>() != nullptr;
        // Rotatorを追加済みか
        const bool hasRotator = gameObject.GetComponent<RotatorComponent>() != nullptr;
        // Sway 2Dを追加済みか
        const bool hasSway2D =
            gameObject.GetComponent<
                Sway2DComponent>() != nullptr;
        // Blink 2Dを追加済みか
        const bool hasBlink2D =
            gameObject.GetComponent<
                Blink2DComponent>() != nullptr;
        // Sprite Skin 2Dを追加済みか
        const bool hasSpriteSkin2D =
            gameObject.GetComponent<
                SpriteSkin2DComponent>() != nullptr;
        // Rig 2Dを追加済みか
        const bool hasRig2D =
            gameObject.GetComponent<
                Rig2DComponent>() != nullptr;
        // Keyform 2Dを追加済みか
        const bool hasKeyform2D =
            gameObject.GetComponent<
                Keyform2DComponent>() != nullptr;
        // Billboardを追加済みか
        const bool hasBillboard =
            gameObject.GetComponent<
                BillboardComponent>() != nullptr;
        // Transform Animatorを追加済みか
        const bool hasAnimator =
            gameObject.GetComponent<
                TransformAnimatorComponent>() != nullptr;
        // Input Moverを追加済みか
        const bool hasInputMover =
            gameObject.GetComponent<
                InputMoverComponent>() != nullptr;
        // Character Controllerを追加済みか
        const bool hasCharacterController =
            gameObject.GetComponent<
                CharacterControllerComponent>() != nullptr;
        // Rigidbodyを追加済みか
        const bool hasRigidbody = gameObject.GetComponent<RigidbodyComponent>() != nullptr;
        // Jointを追加済みか
        const bool hasJoint =
            gameObject.GetComponent<JointComponent>() != nullptr;
        // LOD Groupを追加済みか
        const bool hasLODGroup =
            gameObject.GetComponent<
                LODGroupComponent>() != nullptr;

        if (beginCategorySection("Rendering"))
        {
            ImGui::BeginDisabled(hasCamera);
            if (showComponent("Camera", "Rendering")
                && ImGui::Selectable("Camera"))
            {
                // 追加したCamera
                auto& camera = gameObject.AddComponent<CameraComponent>();
                if (m_scene.MainCamera() == nullptr)
                {
                    m_scene.SetMainCamera(camera);
                }
                RecordHistory();
                SetStatus("Cameraを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasDirectionalLight);
            if (showComponent("Directional Light", "Rendering")
                && ImGui::Selectable("Directional Light"))
            {
                gameObject.AddComponent<
                    DirectionalLightComponent>();
                RecordHistory();
                SetStatus("Directional Lightを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasPointLight);
            if (showComponent("Point Light", "Rendering")
                && ImGui::Selectable("Point Light"))
            {
                gameObject.AddComponent<PointLightComponent>();
                RecordHistory();
                SetStatus("Point Lightを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasSpotLight);
            if (showComponent("Spot Light", "Rendering")
                && ImGui::Selectable("Spot Light"))
            {
                gameObject.AddComponent<SpotLightComponent>();
                RecordHistory();
                SetStatus("Spot Lightを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasLight2D);
            if (showComponent("Light 2D", "Rendering")
                && ImGui::Selectable("Light 2D"))
            {
                gameObject.AddComponent<Light2DComponent>();
                RecordHistory();
                SetStatus("Light 2Dを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasRenderCulling);
            if (showComponent("描画カリング", "Rendering")
                && ImGui::Selectable("描画カリング"))
            {
                gameObject.AddComponent<
                    RenderCullingComponent>();
                RecordHistory();
                SetStatus("描画カリングを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasReflectionProbe);
            if (showComponent(
                    "リフレクションプローブ",
                    "Rendering")
                && ImGui::Selectable(
                    "リフレクションプローブ"))
            {
                gameObject.AddComponent<
                    ReflectionProbeComponent>();
                RecordHistory();
                SetStatus(
                    "リフレクションプローブを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasMesh);
            if (showComponent("Mesh Renderer (Cube)", "Rendering")
                && ImGui::Selectable("Mesh Renderer (Cube)"))
            {
                gameObject.AddComponent<MeshRendererComponent>(PrimitiveShape::Cube);
                RecordHistory();
                SetStatus("Mesh Rendererを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasModel);
            if (showComponent("Model Renderer", "Rendering")
                && ImGui::Selectable("Model Renderer"))
            {
                gameObject.AddComponent<ModelRendererComponent>();
                RecordHistory();
                SetStatus("Model Rendererを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasSprite);
            if (showComponent("Sprite Renderer", "Rendering")
                && ImGui::Selectable("Sprite Renderer"))
            {
                gameObject.AddComponent<SpriteRendererComponent>();
                RecordHistory();
                SetStatus("Sprite Rendererを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasSpriteMask);
            if (showComponent("Sprite Mask", "Rendering")
                && ImGui::Selectable("Sprite Mask"))
            {
                gameObject.AddComponent<
                    SpriteMaskComponent>();
                RecordHistory();
                SetStatus("Sprite Maskを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasSpriteAnimator);
            if (showComponent("Sprite Animator", "Rendering")
                && ImGui::Selectable("Sprite Animator"))
            {
                gameObject.AddComponent<
                    SpriteAnimatorComponent>();
                RecordHistory();
                SetStatus("Sprite Animatorを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasTilemap);
            if (showComponent("Tilemap", "Rendering")
                && ImGui::Selectable("Tilemap"))
            {
                gameObject.AddComponent<
                    TilemapComponent>();
                m_tilePaletteSelectedTile = 0;
                m_tilemapTool =
                    TilemapTool::Paint;
                RecordHistory();
                SetStatus(
                    "Tilemapを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasParallaxLayer);
            if (showComponent("Parallax Layer", "Rendering")
                && ImGui::Selectable("Parallax Layer"))
            {
                gameObject.AddComponent<
                    ParallaxLayerComponent>();
                RecordHistory();
                SetStatus(
                    "Parallax Layerを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasParticles);
            if (showComponent("Particle System", "Rendering")
                && ImGui::Selectable("Particle System"))
            {
                gameObject.AddComponent<
                    ParticleSystemComponent>();
                RecordHistory();
                SetStatus(
                    "Particle Systemを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasSpriteParticles2D);
            if (showComponent(
                    "2D Sprite Particles",
                    "Rendering")
                && ImGui::Selectable(
                    "2D Sprite Particles"))
            {
                gameObject.AddComponent<
                    SpriteParticles2DComponent>();
                RecordHistory();
                SetStatus(
                    "2D Sprite Particlesを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasText);
            if (showComponent("Text Renderer", "Rendering")
                && ImGui::Selectable("Text Renderer"))
            {
                gameObject.AddComponent<TextRendererComponent>();
                RecordHistory();
                SetStatus("Text Rendererを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasLODGroup);
            if (showComponent("LOD Group", "Rendering")
                && ImGui::Selectable("LOD Group"))
            {
                gameObject.AddComponent<
                    LODGroupComponent>();
                RecordHistory();
                SetStatus(
                    "LOD Groupを追加しました");
            }
            ImGui::EndDisabled();

            endCategorySection();
        }

        if (beginCategorySection("Physics"))
        {
            ImGui::BeginDisabled(hasCircleCollider2D);
            if (showComponent("Circle Collider 2D", "Physics")
                && ImGui::Selectable("Circle Collider 2D"))
            {
                gameObject.AddComponent<
                    CircleCollider2DComponent>();
                RecordHistory();
                SetStatus(
                    "Circle Collider 2Dを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasCollider2D);
            if (showComponent("Box Collider 2D", "Physics")
                && ImGui::Selectable("Box Collider 2D"))
            {
                gameObject.AddComponent<BoxCollider2DComponent>();
                RecordHistory();
                SetStatus("Box Collider 2Dを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasPolygonCollider2D);
            if (showComponent("Polygon Collider 2D", "Physics")
                && ImGui::Selectable("Polygon Collider 2D"))
            {
                gameObject.AddComponent<
                    PolygonCollider2DComponent>();
                RecordHistory();
                SetStatus(
                    "Polygon Collider 2Dを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasCollider3D);
            if (showComponent("Box Collider 3D", "Physics")
                && ImGui::Selectable("Box Collider 3D"))
            {
                gameObject.AddComponent<BoxCollider3DComponent>();
                RecordHistory();
                SetStatus("Box Collider 3Dを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasCapsuleCollider3D);
            if (showComponent("Capsule Collider 3D", "Physics")
                && ImGui::Selectable("Capsule Collider 3D"))
            {
                gameObject.AddComponent<
                    CapsuleCollider3DComponent>();
                RecordHistory();
                SetStatus(
                    "Capsule Collider 3Dを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasSphereCollider3D);
            if (showComponent("Sphere Collider 3D", "Physics")
                && ImGui::Selectable(
                    "Sphere Collider 3D"))
            {
                gameObject.AddComponent<
                    SphereCollider3DComponent>();
                RecordHistory();
                SetStatus(
                    "Sphere Collider 3Dを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasHullCollider3D);
            if (showComponent("Convex Hull Collider", "Physics")
                && ImGui::Selectable(
                    "Convex Hull Collider"))
            {
                gameObject.AddComponent<
                    ConvexHullCollider3DComponent>();
                RecordHistory();
                SetStatus(
                    "Convex Hull Colliderを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasMeshCollider3D);
            if (showComponent("Mesh Collider", "Physics")
                && ImGui::Selectable("Mesh Collider"))
            {
                // モデル未指定ならModelRendererから自動で借ります。
                gameObject.AddComponent<
                    MeshCollider3DComponent>();
                RecordHistory();
                SetStatus(
                    "Mesh Colliderを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasCharacterController);
            if (showComponent("Character Controller", "Physics")
                && ImGui::Selectable("Character Controller"))
            {
                gameObject.AddComponent<
                    CharacterControllerComponent>();
                RecordHistory();
                SetStatus(
                    "Character Controllerを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasRigidbody);
            if (showComponent("Rigidbody", "Physics")
                && ImGui::Selectable("Rigidbody"))
            {
                gameObject.AddComponent<RigidbodyComponent>();
                RecordHistory();
                SetStatus("Rigidbodyを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasJoint);
            if (showComponent("Joint", "Physics")
                && ImGui::Selectable("Joint"))
            {
                gameObject.AddComponent<JointComponent>();
                RecordHistory();
                SetStatus("Jointを追加しました");
            }
            ImGui::EndDisabled();

            endCategorySection();
        }

        if (beginCategorySection("Navigation"))
        {
            ImGui::BeginDisabled(hasNavMesh);
            if (showComponent("NavMesh Surface", "Navigation")
                && ImGui::Selectable(
                    "NavMesh Surface"))
            {
                gameObject.AddComponent<
                    NavMeshComponent>();
                RecordHistory();
                SetStatus(
                    "NavMesh Surfaceを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(
                hasNavMeshAgent);
            if (showComponent("NavMesh Agent", "Navigation")
                && ImGui::Selectable(
                    "NavMesh Agent"))
            {
                gameObject.AddComponent<
                    NavMeshAgentComponent>();
                RecordHistory();
                SetStatus(
                    "NavMesh Agentを追加しました");
            }
            ImGui::EndDisabled();

            endCategorySection();
        }

        if (beginCategorySection("Animation"))
        {
            ImGui::BeginDisabled(hasRotator);
            if (showComponent("Rotator", "Animation")
                && ImGui::Selectable("Rotator"))
            {
                gameObject.AddComponent<RotatorComponent>();
                RecordHistory();
                SetStatus("Rotatorを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasSway2D);
            if (showComponent("Sway 2D", "Animation")
                && ImGui::Selectable("Sway 2D"))
            {
                gameObject.AddComponent<
                    Sway2DComponent>();
                RecordHistory();
                SetStatus("Sway 2Dを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasBlink2D);
            if (showComponent("Blink 2D", "Animation")
                && ImGui::Selectable("Blink 2D"))
            {
                gameObject.AddComponent<
                    Blink2DComponent>();
                RecordHistory();
                SetStatus("Blink 2Dを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasSpriteSkin2D);
            if (showComponent("Sprite Skin 2D", "Animation")
                && ImGui::Selectable("Sprite Skin 2D"))
            {
                gameObject.AddComponent<
                    SpriteSkin2DComponent>();
                RecordHistory();
                SetStatus("Sprite Skin 2Dを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasRig2D);
            if (showComponent("Rig 2D", "Animation")
                && ImGui::Selectable("Rig 2D"))
            {
                gameObject.AddComponent<Rig2DComponent>();
                RecordHistory();
                SetStatus("Rig 2Dを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasKeyform2D);
            if (showComponent("Keyform 2D", "Animation")
                && ImGui::Selectable("Keyform 2D"))
            {
                gameObject.AddComponent<Keyform2DComponent>();
                RecordHistory();
                SetStatus("Keyform 2Dを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasBillboard);
            if (showComponent("Billboard", "Animation")
                && ImGui::Selectable("Billboard"))
            {
                gameObject.AddComponent<
                    BillboardComponent>();
                RecordHistory();
                SetStatus(
                    "Billboardを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasAnimator);
            if (showComponent("Transform Animator", "Animation")
                && ImGui::Selectable(
                    "Transform Animator"))
            {
                gameObject.AddComponent<
                    TransformAnimatorComponent>();
                RecordHistory();
                SetStatus(
                    "Transform Animatorを追加しました");
            }
            ImGui::EndDisabled();

            endCategorySection();
        }

        if (beginCategorySection("Audio"))
        {
            ImGui::BeginDisabled(hasAudioListener);
            if (showComponent("Audio Listener", "Audio")
                && ImGui::Selectable("Audio Listener"))
            {
                gameObject.AddComponent<
                    AudioListenerComponent>();
                RecordHistory();
                SetStatus("Audio Listenerを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasAudio);
            if (showComponent("Audio Source", "Audio")
                && ImGui::Selectable("Audio Source"))
            {
                gameObject.AddComponent<AudioSourceComponent>();
                RecordHistory();
                SetStatus("Audio Sourceを追加しました");
            }
            ImGui::EndDisabled();

            endCategorySection();
        }

        if (beginCategorySection("UI"))
        {
            ImGui::BeginDisabled(hasUICanvas);
            if (showComponent("UI Canvas", "UI")
                && ImGui::Selectable("UI Canvas"))
            {
                gameObject.AddComponent<
                    UICanvasComponent>();
                RecordHistory();
                SetStatus(
                    "UI Canvasを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasUIRect);
            if (showComponent("UI Rect Transform", "UI")
                && ImGui::Selectable(
                    "UI Rect Transform"))
            {
                gameObject.AddComponent<
                    UIRectTransformComponent>();
                RecordHistory();
                SetStatus(
                    "UI Rect Transformを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasUIButton);
            if (showComponent("UI Button", "UI")
                && ImGui::Selectable("UI Button"))
            {
                if (!hasUIRect)
                {
                    gameObject.AddComponent<
                        UIRectTransformComponent>();
                }
                gameObject.AddComponent<
                    UIButtonComponent>();
                RecordHistory();
                SetStatus(
                    "UI Buttonを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasUIImage);
            if (showComponent("UI Image", "UI")
                && ImGui::Selectable("UI Image"))
            {
                if (!hasUIRect)
                {
                    gameObject.AddComponent<
                        UIRectTransformComponent>();
                }
                gameObject.AddComponent<
                    UIImageComponent>();
                RecordHistory();
                SetStatus("UI Imageを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasUIToggle);
            if (showComponent("UI Toggle", "UI")
                && ImGui::Selectable("UI Toggle"))
            {
                if (!hasUIRect)
                {
                    gameObject.AddComponent<
                        UIRectTransformComponent>();
                }
                gameObject.AddComponent<
                    UIToggleComponent>();
                RecordHistory();
                SetStatus("UI Toggleを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasUISlider);
            if (showComponent("UI Slider", "UI")
                && ImGui::Selectable("UI Slider"))
            {
                if (!hasUIRect)
                {
                    gameObject.AddComponent<
                        UIRectTransformComponent>();
                }
                gameObject.AddComponent<
                    UISliderComponent>();
                RecordHistory();
                SetStatus("UI Sliderを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasUIInputField);
            if (showComponent("UI Input Field", "UI")
                && ImGui::Selectable("UI Input Field"))
            {
                if (!hasUIRect)
                {
                    gameObject.AddComponent<
                        UIRectTransformComponent>();
                }
                gameObject.AddComponent<
                    UIInputFieldComponent>();
                RecordHistory();
                SetStatus(
                    "UI Input Fieldを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasUILayoutGroup);
            if (showComponent("UI Layout Group", "UI")
                && ImGui::Selectable("UI Layout Group"))
            {
                if (!hasUIRect)
                {
                    gameObject.AddComponent<
                        UIRectTransformComponent>();
                }
                gameObject.AddComponent<
                    UILayoutGroupComponent>();
                RecordHistory();
                SetStatus(
                    "UI Layout Groupを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasUIScrollView);
            if (showComponent("UI Scroll View", "UI")
                && ImGui::Selectable("UI Scroll View"))
            {
                if (!hasUIRect)
                {
                    gameObject.AddComponent<
                        UIRectTransformComponent>();
                }
                gameObject.AddComponent<
                    UIScrollViewComponent>();
                RecordHistory();
                SetStatus(
                    "UI Scroll Viewを追加しました");
            }
            ImGui::EndDisabled();

            endCategorySection();
        }

        if (beginCategorySection("Gameplay"))
        {
            ImGui::BeginDisabled(gameObject.GetComponent<NetworkIdentityComponent>() != nullptr);
            if (showComponent("Network Identity", "Gameplay") && ImGui::Selectable("Network Identity"))
            {
                // 追加したNetwork Identity
                auto& identity = gameObject.AddComponent<NetworkIdentityComponent>();
                identity.SetSceneKey("object." + std::to_string(gameObject.Id()));
                RecordHistory();
                SetStatus("Network Identityを追加しました");
            }
            ImGui::EndDisabled();

            ImGui::BeginDisabled(hasInputMover);
            if (showComponent("Input Mover", "Gameplay")
                && ImGui::Selectable("Input Mover"))
            {
                gameObject.AddComponent<
                    InputMoverComponent>();
                RecordHistory();
                SetStatus("Input Moverを追加しました");
            }
            ImGui::EndDisabled();

            endCategorySection();
        }

        // 空のScript一覧を表示したか
        bool showedEmptyModuleNotice = false;
        // 現在のGame Module
        if (auto* module = GameModuleHost::Current();
            module != nullptr
            && matchesCategory("Scripts")
            && (module->RegisteredComponents().empty()
                ? loweredSearch.empty()
                : std::ranges::any_of(
                    module->RegisteredComponents(),
                    [&matchesName](const auto& registration)
                    {
                        return matchesName(
                            registration.displayName);
                    })))
        {
            if (beginCategorySection("Scripts"))
            {
                ImGui::SeparatorText(
                    "Game Module (C++)");
                if (module->RegisteredComponents().empty())
                {
                    showedEmptyModuleNotice = true;
                    ImGui::TextDisabled(
                        "登録されたC++ Componentはありません");
                    if (!module->LastError().empty())
                    {
                        ImGui::TextWrapped(
                            "%s",
                            module->LastError().c_str());
                    }
                }
                // Game Moduleの登録Component
                for (const auto& registration :
                    module->RegisteredComponents())
                {
                    // 同型Scriptを追加済みか
                    const bool alreadyAdded =
                        std::ranges::any_of(
                            gameObject.Components(),
                            [&registration](
                                const std::unique_ptr<
                                    Component>& component)
                            {
                                // 既存Native Script
                                const auto* script =
                                    dynamic_cast<
                                        const NativeScriptComponent*>(
                                            component.get());
                                return script != nullptr
                                    && script->ScriptType()
                                        == registration.typeName;
                            });
                    ImGui::BeginDisabled(alreadyAdded);
                    // 検索一覧に表示するComponent名
                    const std::string label =
                        registration.displayName
                        + "##"
                        + registration.typeName;
                    if (showComponent(
                            registration.displayName,
                            "Scripts")
                        && ImGui::Selectable(
                            label.c_str()))
                    {
                        gameObject.AddComponent<
                            NativeScriptComponent>(
                                registration.typeName);
                        RecordHistory();
                        SetStatus(
                            registration.displayName
                            + "を追加しました");
                    }
                    ImGui::EndDisabled();
                }
                endCategorySection();
            }
        }

        if (!showCategoryHeaders
            && visibleComponentCount == 0
            && !showedEmptyModuleNotice)
        {
            ImGui::TextDisabled("No components found.");
        }

        ImGui::EndPopup();
    }
}
