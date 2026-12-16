


function(add_exec_test test_name)

	add_executable(test_${test_name} "${test_name}.cpp")

	target_link_libraries(test_${test_name} vroum3d vroum3d_shaders)

	target_link_options(test_${test_name} PRIVATE ${EXEC_LINK_OPTS})

	target_compile_options(test_${test_name} PRIVATE "${VROUM3D_CXXFLAGS}")
	target_compile_definitions(test_${test_name} PRIVATE "VROUM3D_TESTING")

	add_test(NAME ${test_name} COMMAND test_${test_name})
endfunction()

if(VROUM3D_TESTS)
  add_exec_test(allocator_log)
  add_exec_test(allocator)
  add_exec_test(allocator_nooverlap)
  add_exec_test(allocator_fsb)
  add_exec_test(allocator_mt)
  add_exec_test(bag_simple)
  add_exec_test(buffer)
  add_exec_test(vecs)
  add_exec_test(mats)
  add_exec_test(pipeline)
  add_exec_test(descriptor_sets)
  add_exec_test(compute_pipeline)
  add_exec_test(large_buffers)
  add_exec_test(submit_semaphore)
  add_exec_test(queue_mt)
  add_exec_test(gui_elements)
  add_exec_test(geometry_processor)
  add_exec_test(pbr_scene)
  add_exec_test(pbr_animation)
  add_exec_test(collision)
endif()
