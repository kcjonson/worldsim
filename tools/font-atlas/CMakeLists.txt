# Generate the SDF font atlases as a build step so a fresh checkout runs without a
# manual tool invocation. The PNGs are gitignored build artifacts, rebuilt when the
# source font changes; the JSON metadata regenerates deterministically.
#
# Each entry is "AtlasBaseName:SourceTTF". The atlas base names must match
# kFontAtlases in libs/theme/theme/Fonts.h, which each app hands to salal's FontRenderer
# through AppConfig; salal ships no fonts, so this repo makes them here and stage_fonts
# (cmake/stage-fonts.cmake) copies fonts/ beside each app's exe.
set(SDF_FONT_ATLASES
    "Roboto-SDF:Roboto-Regular.ttf"
    "ChakraPetch-SDF:ChakraPetch-SemiBold.ttf"
    "Barlow-SDF:Barlow-Regular.ttf"
    "JetBrainsMono-SDF:JetBrainsMono-Regular.ttf"
)

set(SDF_ATLAS_OUTPUTS "")
foreach(atlas_entry ${SDF_FONT_ATLASES})
    string(REPLACE ":" ";" atlas_parts ${atlas_entry})
    list(GET atlas_parts 0 atlas_name)
    list(GET atlas_parts 1 atlas_ttf)

    set(atlas_png ${CMAKE_SOURCE_DIR}/fonts/${atlas_name}.png)
    set(atlas_json ${CMAKE_SOURCE_DIR}/fonts/${atlas_name}.json)

    add_custom_command(
        OUTPUT ${atlas_png} ${atlas_json}
        COMMAND $<TARGET_FILE:generate_sdf_atlas>
            --font ${CMAKE_SOURCE_DIR}/fonts/${atlas_ttf}
            --output ${atlas_png}
            --metadata ${atlas_json}
        DEPENDS generate_sdf_atlas ${CMAKE_SOURCE_DIR}/fonts/${atlas_ttf}
        COMMENT "Generating SDF font atlas (fonts/${atlas_name}.png)"
        VERBATIM
    )

    list(APPEND SDF_ATLAS_OUTPUTS ${atlas_png} ${atlas_json})
endforeach()

add_custom_target(font-atlas DEPENDS ${SDF_ATLAS_OUTPUTS})

# For stage_fonts
set(SDF_ATLAS_OUTPUTS ${SDF_ATLAS_OUTPUTS} PARENT_SCOPE)
