#include "gnome_settings.h"

GSettings *SettingsIfInstalled(const char *schema)
{
    GSettingsSchemaSource *source = g_settings_schema_source_get_default();
    if (source == nullptr)
        return nullptr;
    GSettingsSchema *found = g_settings_schema_source_lookup(source, schema, TRUE);
    if (found == nullptr)
        return nullptr;
    g_settings_schema_unref(found);
    return g_settings_new(schema);
}

InputSources ReadInputSources(GSettings *settings, const char *key)
{
    InputSources sources;
    GVariant *list = g_settings_get_value(settings, key);
    GVariantIter iter;
    g_variant_iter_init(&iter, list);
    const char *type = nullptr;
    const char *id = nullptr;
    while (g_variant_iter_next(&iter, "(&s&s)", &type, &id))
        sources.emplace_back(type, id);
    g_variant_unref(list);
    return sources;
}

void WriteInputSources(GSettings *settings, const char *key, const InputSources &sources)
{
    GVariantBuilder builder;
    g_variant_builder_init(&builder, G_VARIANT_TYPE("a(ss)"));
    for (const auto &[type, id] : sources)
        g_variant_builder_add(&builder, "(ss)", type.c_str(), id.c_str());
    g_settings_set_value(settings, key, g_variant_builder_end(&builder));
}
