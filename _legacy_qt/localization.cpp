#include "localization.h"
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDir>
#include <QDebug>
#include <QCoreApplication>

Localization& Localization::instance()
{
    static Localization inst;
    return inst;
}

bool Localization::loadLanguage(const QString &langCode)
{
    m_currentLang = langCode;
    m_strings.clear();

    // Try to load from external JSON file first
    QStringList searchPaths = {
        QDir::currentPath() + "/lang/" + langCode + ".json",
        QDir::currentPath() + "/languages/" + langCode + ".json",
        QCoreApplication::applicationDirPath() + "/lang/" + langCode + ".json",
        QCoreApplication::applicationDirPath() + "/languages/" + langCode + ".json",
    };

    for (const QString &path : searchPaths) {
        QFile file(path);
        if (file.open(QIODevice::ReadOnly)) {
            QByteArray data = file.readAll();
            file.close();
            QJsonDocument doc = QJsonDocument::fromJson(data);
            if (!doc.isNull() && doc.isObject()) {
                QJsonObject obj = doc.object();
                for (auto it = obj.begin(); it != obj.end(); ++it) {
                    m_strings[it.key()] = it.value().toString();
                }
                return true;
            }
        }
    }

    // Fallback to built-in defaults
    if (langCode == "zh" || langCode == "zh_CN" || langCode == "zh_TW") {
        loadDefaultChinese();
    } else {
        loadDefaultEnglish();
    }
    return true;
}

QString Localization::tr(const QString &key) const
{
    return m_strings.value(key, key);
}

QStringList Localization::availableLanguages() const
{
    return QStringList() << "en" << "zh";
}

void Localization::loadDefaultEnglish()
{
    m_strings["app_title"] = "BeachLattice";
    m_strings["author"] = "Author";
    m_strings["author_name"] = "bigchungusqi";
    m_strings["file_list"] = "File List";
    m_strings["texture_info"] = "Texture Info";
    m_strings["open_file"] = "Open File";
    m_strings["open_directory"] = "Open Directory";
    m_strings["zoom_in"] = "Zoom In (+)";
    m_strings["zoom_out"] = "Zoom Out (-)";
    m_strings["fit_window"] = "Fit Window";
    m_strings["export_png"] = "Export PNG";
    m_strings["export_model"] = "Export Model (OBJ)";
    m_strings["play"] = "Play";
    m_strings["pause"] = "Pause";
    m_strings["stop"] = "Stop";
    m_strings["frame"] = "Frame";
    m_strings["basic_info"] = "Basic Info";
    m_strings["animation_info"] = "Animation Info";
    m_strings["palette_info"] = "Palette";
    m_strings["statistics"] = "Statistics";
    m_strings["file_name"] = "File Name";
    m_strings["format"] = "Format";
    m_strings["dimensions"] = "Dimensions";
    m_strings["color_depth"] = "Color Depth";
    m_strings["file_size"] = "File Size";
    m_strings["header_size"] = "Header Size";
    m_strings["alpha_channel"] = "Alpha Channel";
    m_strings["frame_count"] = "Frame Count";
    m_strings["frame_height"] = "Frame Height";
    m_strings["palette"] = "Palette";
    m_strings["palette_file"] = "Palette File";
    m_strings["total_pixels"] = "Total Pixels";
    m_strings["actual_bpp"] = "Actual BPP";
    m_strings["drag_hint"] = "Drag files here or use File menu to open";
    m_strings["cannot_parse"] = "Cannot parse file";
    m_strings["no_image_data"] = "No image data";
    m_strings["export_failed"] = "Export Failed";
    m_strings["no_image_to_export"] = "No image to export";
    m_strings["about"] = "About";
    m_strings["version"] = "Version";
    m_strings["supported_formats"] = "Supported Formats";
    m_strings["drag_files_to_view"] = "Drag files to window to view";
    m_strings["theme_dark"] = "Dark Gray";
    m_strings["theme_light"] = "Light Theme";
    m_strings["theme_vintage"] = "Retro Green";
    m_strings["language"] = "Language";
    m_strings["view"] = "View";
    m_strings["help"] = "Help";
    m_strings["exit"] = "Exit";
    m_strings["theme"] = "Theme";
    m_strings["yes"] = "Yes";
    m_strings["no"] = "No";
    m_strings["not_loaded"] = "Not loaded";
    m_strings["loaded"] = "Loaded";
    m_strings["pal_count"] = "PAL Count";
    m_strings["pal_status"] = "PAL Status";
    m_strings["palettes"] = "Palettes";
    m_strings["spr_label"] = "SPR Info";
    m_strings["status_loaded"] = "Loaded";
    m_strings["status_no_palette"] = "Loaded (no palette)";
    m_strings["status_failed"] = "Failed to load";
    m_strings["status_legend"] = "Green = loaded, Orange = missing palette, Red = failed";
    m_strings["file_list_summary"] = "%1 files  -  %2 loaded, %3 missing palette, %4 failed";
    m_strings["models_list"] = "Models (3D)";
    m_strings["models_label"] = "models";
    m_strings["unnamed_model"] = "Unnamed";
    m_strings["parts_label"] = "Parts";
    m_strings["polygons_label"] = "Polys";
    m_strings["vertices_label"] = "Verts";
    m_strings["inherited_from_label"] = "Geometry from";
    m_strings["object_id_label"] = "Object ID";
    m_strings["model_info"] = "Model Info";
    m_strings["poly_type_label"] = "Polygon Types";
    m_strings["model_textures_label"] = "Textures";
    m_strings["no_model_textures"] = "No textures";
    m_strings["texture_loaded_model"] = "texture loaded";
    m_strings["no_model_texture"] = "Model texture file not found";
    m_strings["status_present"] = "found";
    m_strings["status_absent"] = "missing";
    m_strings["bounding_box_label"] = "Bounds";
    m_strings["animated_label"] = "anim";
    m_strings["reflectance_label"] = "Reflectance";
    m_strings["world_open"] = "3D World";
    m_strings["world_reset"] = "Reset View";
    m_strings["world_wireframe"] = "Wireframe";
    m_strings["world_selected_only"] = "Selected Only";
    m_strings["world_title"] = "3D World - %1";
    m_strings["menu_file"] = "&File";
    m_strings["menu_view"] = "&View";
    m_strings["menu_help"] = "&Help";
    m_strings["all_files"] = "All Files (*.*)";
    m_strings["filter_3d_models"] = "3D Models (*.3d *.3D)";
    m_strings["filter_png"] = "PNG Image (*.png)";
    m_strings["model_name"] = "Name";
    m_strings["spr_no_pal_warning"] = "Warning: SPR loaded without a PAL palette - colors may be inaccurate";
    m_strings["msg_loaded"] = "Loaded: %1 [%2x%3]";
    m_strings["msg_exported"] = "Exported: %1";
    m_strings["msg_cannot_save"] = "Cannot save: %1";
    m_strings["export_model_title"] = "Export Model";
    m_strings["filter_obj"] = "Wavefront OBJ (*.obj)";
    m_strings["no_model_to_export"] = "No 3D model loaded";
    m_strings["no_model_to_export_hint"] = "Open a .3D model file first, then export";
    m_strings["export_model_scope_all"] = "Exported all %1 models";
    m_strings["export_model_scope_one"] = "Exported model: %1";
    m_strings["export_model_textures"] = "  textures copied: %1";
    m_strings["export_model_skipped"] = "  missing textures: %1";
    m_strings["msg_model_exported"] = "Model exported: %1";
    m_strings["unit_bytes"] = "bytes";
    m_strings["unit_bit"] = "bit";
    m_strings["fmt_CLUT"] = "color lookup table";
    m_strings["fmt_RGB555"] = "16-bit RGB (555, big-endian)";
    m_strings["fmt_RMAP8"] = "8-bit indexed color";
    m_strings["fmt_TMAP8"] = "8-bit indexed texture";
    m_strings["fmt_TMAP32"] = "32-bit ARGB";
    m_strings["fmt_HMAP"] = "height map";
    m_strings["fmt_PAL"] = "palette set";
    m_strings["fmt_SPR"] = "sprite / texture";
    m_strings["fmt_Unknown"] = "unknown format";
    m_strings["app_subtitle"] = "Asset Viewer & Editor";
    m_strings["title_no_asset"] = "No asset selected";
    m_strings["panel_assets"] = "Asset Browser";
    m_strings["panel_stage"] = "Preview";
    m_strings["panel_inspector"] = "Properties";
    m_strings["panel_foot_hint"] = "Drop files onto the window to load";
    m_strings["tex_inspect"] = "2D Texture Inspector";
    m_strings["log_title"] = "OPERATION LOG / CONSOLE";
    m_strings["log_clear"] = "Clear";
    m_strings["log_boot"] = "BeachLattice started";
    m_strings["log_cleared"] = "Log cleared";
    m_strings["log_scanned"] = "Scanned folder";
    m_strings["stage_hint"] = "Drag to orbit \u00b7 Wheel to zoom";
    m_strings["meta_target"] = "Target";
    m_strings["meta_size"] = "Size";
    m_strings["meta_format"] = "Format";
    m_strings["menu_tools"] = "&Tools";
    m_strings["export_png_short"] = "Export PNG";
    m_strings["export_model_short"] = "Export OBJ";
    m_strings["open_file_tip"] = "Open a single asset file";
    m_strings["open_directory_tip"] = "Open an asset folder";
    m_strings["status_short_ok"] = "ok";
    m_strings["status_short_nopal"] = "no palette";
    m_strings["status_short_fail"] = "failed";
    m_strings["inspector_hint"] = "Select an item in the asset browser,\nor drop a file onto the window.";
    }

void Localization::loadDefaultChinese()
{
    m_strings["app_title"] = "BeachLattice";
    m_strings["author"] = "\u4f5c\u8005";
    m_strings["author_name"] = "bigchungusqi";
    m_strings["file_list"] = "\u6587\u4ef6\u5217\u8868";
    m_strings["texture_info"] = "\u7eb9\u7406\u4fe1\u606f";
    m_strings["open_file"] = "\u6253\u5f00\u6587\u4ef6";
    m_strings["open_directory"] = "\u6253\u5f00\u76ee\u5f55";
    m_strings["zoom_in"] = "\u653e\u5927 (+)";
    m_strings["zoom_out"] = "\u7f29\u5c0f (-)";
    m_strings["fit_window"] = "\u9002\u5e94\u7a97\u53e3";
    m_strings["export_png"] = "\u5bfc\u51fa PNG";
    m_strings["export_model"] = "\u5bfc\u51fa\u6a21\u578b (OBJ)";
    m_strings["play"] = "\u64ad\u653e";
    m_strings["pause"] = "\u6682\u505c";
    m_strings["stop"] = "\u505c\u6b62";
    m_strings["frame"] = "\u5e27";
    m_strings["basic_info"] = "\u57fa\u672c\u4fe1\u606f";
    m_strings["animation_info"] = "\u52a8\u753b\u4fe1\u606f";
    m_strings["palette_info"] = "\u8c03\u8272\u677f";
    m_strings["statistics"] = "\u7edf\u8ba1\u4fe1\u606f";
    m_strings["file_name"] = "\u6587\u4ef6\u540d";
    m_strings["format"] = "\u683c\u5f0f";
    m_strings["dimensions"] = "\u5c3a\u5bf8";
    m_strings["color_depth"] = "\u989c\u8272\u6df1\u5ea6";
    m_strings["file_size"] = "\u6587\u4ef6\u5927\u5c0f";
    m_strings["header_size"] = "\u5934\u90e8\u5927\u5c0f";
    m_strings["alpha_channel"] = "Alpha \u901a\u9053";
    m_strings["frame_count"] = "\u5e27\u6570";
    m_strings["frame_height"] = "\u5355\u5e27\u9ad8\u5ea6";
    m_strings["palette"] = "\u8c03\u8272\u677f";
    m_strings["palette_file"] = "\u8c03\u8272\u677f\u6587\u4ef6";
    m_strings["total_pixels"] = "\u603b\u50cf\u7d20\u6570";
    m_strings["actual_bpp"] = "\u5b9e\u9645\u6bd4\u7279\u7387";
    m_strings["drag_hint"] = "\u62d6\u653e\u6587\u4ef6\u5230\u6b64\u5904\u6216\u4f7f\u7528\u6587\u4ef6\u83dc\u5355\u6253\u5f00";
    m_strings["cannot_parse"] = "\u65e0\u6cd5\u89e3\u6790\u6587\u4ef6";
    m_strings["no_image_data"] = "\u65e0\u56fe\u50cf\u6570\u636e";
    m_strings["export_failed"] = "\u5bfc\u51fa\u5931\u8d25";
    m_strings["no_image_to_export"] = "\u6ca1\u6709\u53ef\u5bfc\u51fa\u7684\u56fe\u50cf";
    m_strings["about"] = "\u5173\u4e8e";
    m_strings["version"] = "\u7248\u672c";
    m_strings["supported_formats"] = "\u652f\u6301\u683c\u5f0f";
    m_strings["drag_files_to_view"] = "\u62d6\u653e\u6587\u4ef6\u5230\u7a97\u53e3\u5373\u53ef\u67e5\u770b";
    m_strings["theme_dark"] = "\u6d45\u9ed1\u4e3b\u9898";
    m_strings["theme_light"] = "\u6d45\u8272\u4e3b\u9898";
    m_strings["theme_vintage"] = "\u590d\u53e4\u6d45\u7eff";
    m_strings["language"] = "\u8bed\u8a00";
    m_strings["view"] = "\u89c6\u56fe";
    m_strings["help"] = "\u5e2e\u52a9";
    m_strings["exit"] = "\u9000\u51fa";
    m_strings["theme"] = "\u4e3b\u9898";
    m_strings["yes"] = "是";
    m_strings["no"] = "否";
    m_strings["not_loaded"] = "未加载";
    m_strings["loaded"] = "已加载";
    m_strings["pal_count"] = "PAL 数量";
    m_strings["pal_status"] = "PAL 状态";
    m_strings["palettes"] = "调色板数";
    m_strings["spr_label"] = "SPR 信息";
    m_strings["status_loaded"] = "已加载";
    m_strings["status_no_palette"] = "已加载（缺调色板）";
    m_strings["status_failed"] = "加载失败";
    m_strings["status_legend"] = "绿=正常，橙=缺调色板，红=加载失败";
    m_strings["file_list_summary"] = "%1 个文件 - %2 正常，%3 缺调色板，%4 失败";
    m_strings["models_list"] = "\u6a21\u578b\u5217\u8868 (3D)";
    m_strings["models_label"] = "\u4e2a\u6a21\u578b";
    m_strings["unnamed_model"] = "\u672a\u547d\u540d\u6a21\u578b";
    m_strings["parts_label"] = "\u90e8\u4ef6";
    m_strings["polygons_label"] = "\u591a\u8fb9\u5f62";
    m_strings["vertices_label"] = "\u9876\u70b9";
    m_strings["inherited_from_label"] = "\u51e0\u4f55\u7ee7\u627f\u81ea";
    m_strings["object_id_label"] = "\u5bf9\u8c61 ID";
    m_strings["model_info"] = "\u6a21\u578b\u4fe1\u606f";
    m_strings["poly_type_label"] = "\u591a\u8fb9\u5f62\u7c7b\u578b";
    m_strings["model_textures_label"] = "\u8d34\u56fe";
    m_strings["no_model_textures"] = "\u65e0\u8d34\u56fe";
    m_strings["texture_loaded_model"] = "\u5df2\u52a0\u8f7d\u8d34\u56fe";
    m_strings["no_model_texture"] = "\u672a\u627e\u5230\u6a21\u578b\u8d34\u56fe\u6587\u4ef6";
    m_strings["status_present"] = "\u5df2\u627e\u5230";
    m_strings["status_absent"] = "\u7f3a\u5931";
    m_strings["bounding_box_label"] = "\u5305\u56f4\u76d2";
    m_strings["animated_label"] = "\u52a8\u753b";
    m_strings["reflectance_label"] = "\u53cd\u5c04\u8d34\u56fe";
    m_strings["world_open"] = "3D \u4e16\u754c";
    m_strings["world_reset"] = "\u91cd\u7f6e\u89c6\u89d2";
    m_strings["world_wireframe"] = "\u7ebf\u6846";
    m_strings["world_selected_only"] = "\u4ec5\u9009\u4e2d\u6a21\u578b";
    m_strings["world_title"] = "3D \u4e16\u754c - %1";
    m_strings["menu_file"] = "\u6587\u4ef6(&F)";
    m_strings["menu_view"] = "\u89c6\u56fe(&V)";
    m_strings["menu_help"] = "\u5e2e\u52a9(&H)";
    m_strings["all_files"] = "\u6240\u6709\u6587\u4ef6 (*.*)";
    m_strings["filter_3d_models"] = "3D \u6a21\u578b (*.3d *.3D)";
    m_strings["filter_png"] = "PNG \u56fe\u7247 (*.png)";
    m_strings["model_name"] = "\u540d\u79f0";
    m_strings["spr_no_pal_warning"] = "\u8b66\u544a\uff1aSPR \u672a\u627e\u5230 PAL \u8c03\u8272\u677f\uff0c\u989c\u8272\u53ef\u80fd\u4e0d\u51c6\u786e";
    m_strings["msg_loaded"] = "\u5df2\u52a0\u8f7d\uff1a%1 [%2x%3]";
    m_strings["msg_exported"] = "\u5df2\u5bfc\u51fa\uff1a%1";
    m_strings["msg_cannot_save"] = "\u65e0\u6cd5\u4fdd\u5b58\uff1a%1";
    m_strings["export_model_title"] = "\u5bfc\u51fa\u6a21\u578b";
    m_strings["filter_obj"] = "Wavefront OBJ (*.obj)";
    m_strings["no_model_to_export"] = "\u672a\u52a0\u8f7d 3D \u6a21\u578b";
    m_strings["no_model_to_export_hint"] = "\u8bf7\u5148\u6253\u5f00 .3D \u6a21\u578b\u6587\u4ef6\uff0c\u518d\u5bfc\u51fa";
    m_strings["export_model_scope_all"] = "\u5df2\u5bfc\u51fa\u5168\u90e8 %1 \u4e2a\u6a21\u578b";
    m_strings["export_model_scope_one"] = "\u5df2\u5bfc\u51fa\u6a21\u578b\uff1a%1";
    m_strings["export_model_textures"] = "  \u5df2\u590d\u5236\u8d34\u56fe\uff1a%1";
    m_strings["export_model_skipped"] = "  \u7f3a\u5931\u8d34\u56fe\uff1a%1";
    m_strings["msg_model_exported"] = "\u6a21\u578b\u5df2\u5bfc\u51fa\uff1a%1";
    m_strings["unit_bytes"] = "\u5b57\u8282";
    m_strings["unit_bit"] = "\u4f4d";
    m_strings["fmt_CLUT"] = "\u8c03\u8272\u677f";
    m_strings["fmt_RGB555"] = "16 \u4f4d RGB\uff08555\uff0c\u5927\u7aef\uff09";
    m_strings["fmt_RMAP8"] = "8 \u4f4d\u7d22\u5f15\u8272";
    m_strings["fmt_TMAP8"] = "8 \u4f4d\u7d22\u5f15\u7eb9\u7406";
    m_strings["fmt_TMAP32"] = "32 \u4f4d ARGB";
    m_strings["fmt_HMAP"] = "\u9ad8\u5ea6\u56fe";
    m_strings["fmt_PAL"] = "\u8c03\u8272\u677f\u7ec4";
    m_strings["fmt_SPR"] = "\u7cbe\u7075 / \u7eb9\u7406";
    m_strings["fmt_Unknown"] = "\u672a\u77e5\u683c\u5f0f";
    m_strings["app_subtitle"] = "\u8d44\u6e90\u9884\u89c8\u4e0e\u4fee\u6539\u5668";
    m_strings["title_no_asset"] = "\u672a\u9009\u62e9\u8d44\u6e90";
    m_strings["panel_assets"] = "\u8d44\u6e90\u6d4f\u89c8\u5668";
    m_strings["panel_stage"] = "\u9884\u89c8";
    m_strings["panel_inspector"] = "\u5c5e\u6027\u68c0\u89c6\u5668";
    m_strings["panel_foot_hint"] = "\u62d6\u62fd\u6587\u4ef6\u5230\u7a97\u53e3\u5373\u53ef\u8f7d\u5165";
    m_strings["tex_inspect"] = "2D \u8d34\u56fe\u68c0\u89c6";
    m_strings["log_title"] = "\u64cd\u4f5c\u65e5\u5fd7 / CONSOLE";
    m_strings["log_clear"] = "\u6e05\u7a7a";
    m_strings["log_boot"] = "BeachLattice \u5df2\u542f\u52a8";
    m_strings["log_cleared"] = "\u65e5\u5fd7\u5df2\u6e05\u7a7a";
    m_strings["log_scanned"] = "\u626b\u63cf\u76ee\u5f55";
    m_strings["stage_hint"] = "\u5de6\u952e\u62d6\u62fd\u65cb\u8f6c \u00b7 \u6eda\u8f6e\u7f29\u653e";
    m_strings["meta_target"] = "\u76ee\u6807";
    m_strings["meta_size"] = "\u5c3a\u5bf8";
    m_strings["meta_format"] = "\u683c\u5f0f";
    m_strings["menu_tools"] = "\u5de5\u5177(&T)";
    m_strings["export_png_short"] = "\u5bfc\u51fa\u8d34\u56fe";
    m_strings["export_model_short"] = "\u5bfc\u51fa\u6a21\u578b";
    m_strings["open_file_tip"] = "\u6253\u5f00\u5355\u4e2a\u8d44\u6e90\u6587\u4ef6";
    m_strings["open_directory_tip"] = "\u6253\u5f00\u8d44\u6e90\u76ee\u5f55";
    m_strings["status_short_ok"] = "\u6b63\u5e38";
    m_strings["status_short_nopal"] = "\u7f3a\u8c03\u8272\u677f";
    m_strings["status_short_fail"] = "\u5931\u8d25";
    m_strings["inspector_hint"] = "\u4ece\u5de6\u4fa7\u8d44\u6e90\u6d4f\u89c8\u5668\u9009\u62e9\u4e00\u9879\uff0c\n\u6216\u628a\u6587\u4ef6\u76f4\u63a5\u62d6\u8fdb\u7a97\u53e3\u3002";
    }
