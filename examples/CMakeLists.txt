


function(add_example ex_name)

	add_executable(${ex_name} "${ex_name}.cpp")

	target_link_libraries(${ex_name} vroum3d vroum3d_shaders)

	target_link_options(${ex_name} PRIVATE ${EXEC_LINK_OPTS})

	target_compile_options(${ex_name} PRIVATE ${VROUM3D_CXXFLAGS})
endfunction()

if(VROUM3D_EXAMPLES)
  add_example(gui)
  add_example(gui_empty)
  add_example(gui_font)
  add_example(gui_grid)
  add_example(gui_dyn_text)
  add_example(gui_widgets)
  add_example(gui_text_entry)
  add_example(gui_layers)
  add_example(gui_dropdown)
  add_example(empty_pipeline)
  add_example(instance)
  add_example(pipeman)
  add_example(simple_pipeline)
  add_example(static)
  add_example(bench_allocator)
  add_example(bench_allocator_mt)
  add_example(accel_struct)
  add_example(ray_query)
  add_example(pbr_scene)
  add_example(pbr_animation)
  add_example(pbr_player)
  add_example(character_creation)

  set(VROUM3D_SHADERS ON)
endif()
