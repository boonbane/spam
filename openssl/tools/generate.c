#define SP_IMPLEMENTATION
#include "sp.h"

#define TREE "build/generate/openssl"

static const c8* roots [] = { "include/", "crypto/", "providers/", "apps/" };
static const c8* extensions [] = { "h", "c", "inc" };
static const c8* configured [] = { "include/openssl/configuration.h", "include/crypto/dso_conf.h" };
static const c8* unset [] = { "CC", "CXX", "CFLAGS", "CPPFLAGS", "LDFLAGS" };
static const c8* settings [] = { "OPENSSL_NO_", "OPENSSL_THREADS", "OPENSSL_RAND_SEED", "OPENSSL_CONFIGURED_API" };

static bool starts_with_any(sp_str_t str, const c8** prefixes, u32 count) {
  sp_for(it, count) {
    if (sp_str_starts_with(str, sp_cstr_as_str(prefixes[it]))) {
      return true;
    }
  }
  return false;
}

static bool equals_any(sp_str_t str, const c8** values, u32 count) {
  sp_for(it, count) {
    if (sp_str_equal_cstr(str, values[it])) {
      return true;
    }
  }
  return false;
}

static sp_err_t check(const c8* command, sp_ps_output_t result) {
  if (result.error) {
    sp_log_err("failed to start {}", sp_fmt_cstr(command));
    return result.error;
  }
  if (result.status.exit_code) {
    sp_log_err("{} exited with {}", sp_fmt_cstr(command), sp_fmt_uint((u32)result.status.exit_code));
    return SP_ERR;
  }
  return SP_OK;
}

static sp_err_t read_settings(sp_mem_t mem, sp_str_t path, sp_da(sp_str_t)* found) {
  sp_str_t content = sp_zero;
  sp_try(sp_io_read_file(mem, path, &content));

  *found = sp_da_new(mem, sp_str_t);
  sp_str_t define = sp_str_lit("define ");
  sp_da(sp_str_t) lines = sp_str_split_c8(mem, content, '\n');
  sp_da_for(lines, it) {
    sp_str_t line = sp_str_trim_right(lines[it]);
    if (!sp_str_starts_with(line, sp_str_lit("#"))) {
      continue;
    }
    line = sp_str_trim_left(sp_str_strip_left(line, sp_str_lit("#")));
    if (!sp_str_starts_with(line, define)) {
      continue;
    }
    if (starts_with_any(sp_str_strip_left(line, define), settings, sp_carr_len(settings))) {
      sp_da_push(*found, line);
    }
  }
  sp_da_sort(*found, sp_str_sort_kernel_alphabetical);
  return SP_OK;
}

static sp_err_t generate() {
  sp_mem_t mem = sp_mem_heap_as_allocator(sp_mem_heap_new());
  sp_str_t work = sp_str_lit("build/generate");
  sp_str_t tree = sp_str_lit(TREE);
  sp_str_t gen = sp_str_lit("gen");

  sp_env_t env = sp_env_capture(mem);
  sp_carr_for(unset, it) {
    sp_env_erase_c(&env, unset[it]);
  }

  sp_ps_output_t located = sp_ps_run_c(mem, (sp_ps_config_cstr_t) {
    .command = "spn",
    .args = { "path", "openssl" },
    .env = { .mode = SP_PS_ENV_EXISTING, .env = env },
  });
  sp_try(check("spn", located));
  sp_str_t openssl = sp_str_trim_right(located.out);

  if (sp_fs_exists(work)) {
    sp_try(sp_fs_remove_dir(work));
  }
  sp_try(sp_fs_create_dir(work));
  sp_try(sp_fs_copy_tree_at(sp_path_at_cwd(openssl), sp_path_at_cwd(tree), SP_FS_ATOMIC_REPLACE));

  sp_try(check("perl", sp_ps_run_c(mem, (sp_ps_config_cstr_t) {
    .command = "perl",
    .args = { "Configure", "no-asm", "no-shared", "no-module", "no-tests", "no-winstore", "linux-x86_64" },
    .cwd = TREE,
    .env = { .mode = SP_PS_ENV_EXISTING, .env = env },
  })));

  sp_ps_output_t database = sp_ps_run_c(mem, (sp_ps_config_cstr_t) {
    .command = "make",
    .args = { "-s", "-pn" },
    .cwd = TREE,
    .env = { .mode = SP_PS_ENV_EXISTING, .env = env },
  });
  sp_try(check("make", database));

  sp_ps_config_t build = {
    .command = sp_str_lit("make"),
    .args = { sp_str_lit("-s"), sp_str_lit("-j8"), sp_str_lit("build_generated") },
    .cwd = tree,
    .env = { .mode = SP_PS_ENV_EXISTING, .env = env },
  };
  sp_str_t prefix = sp_str_lit("GENERATED = ");
  sp_da(sp_str_t) lines = sp_str_split_c8(mem, database.out, '\n');
  sp_da_for(lines, it) {
    if (!sp_str_starts_with(lines[it], prefix)) {
      continue;
    }
    sp_da(sp_str_t) targets = sp_str_split_c8(mem, sp_str_strip_left(lines[it], prefix), ' ');
    sp_da_for(targets, target) {
      if (starts_with_any(targets[target], roots, sp_carr_len(roots))) {
        sp_ps_config_add_arg(mem, &build, sp_str_trim(targets[target]));
      }
    }
    break;
  }
  sp_try(check("make", sp_ps_run(mem, build)));

  sp_ps_output_t info = sp_ps_run_c(mem, (sp_ps_config_cstr_t) {
    .command = "perl",
    .args = { "util/mkbuildinf.pl", "spn", "spn" },
    .cwd = TREE,
    .env = {
      .mode = SP_PS_ENV_EXISTING,
      .env = env,
      .extra = { { "SOURCE_DATE_EPOCH", "0" } },
    },
  });
  sp_try(check("perl", info));
  sp_str_t buildinf = sp_str_lit(TREE "/crypto/buildinf.h");
  if (sp_fs_exists(buildinf)) {
    sp_try(sp_fs_remove_file(buildinf));
  }
  sp_try(sp_fs_create_file_str(buildinf, info.out));

  sp_da(sp_fs_entry_t) entries = sp_zero;
  sp_try(sp_fs_collect_recursive(mem, tree, &entries));

  if (sp_fs_exists(gen)) {
    sp_try(sp_fs_remove_dir(gen));
  }

  u32 copied = 0;
  sp_da_for(entries, it) {
    sp_fs_entry_t* entry = &entries[it];
    if (entry->kind != SP_FS_KIND_FILE) {
      continue;
    }
    if (!starts_with_any(entry->rel, roots, sp_carr_len(roots))) {
      continue;
    }
    if (!equals_any(sp_fs_get_ext(entry->name), extensions, sp_carr_len(extensions))) {
      continue;
    }
    if (equals_any(entry->rel, configured, sp_carr_len(configured))) {
      continue;
    }
    if (sp_fs_exists(sp_fs_join_path(mem, openssl, entry->rel))) {
      continue;
    }
    sp_path_t to = sp_path_at_cwd(sp_fs_join_path(mem, gen, entry->rel));
    sp_try(sp_fs_create_parent_at(to));
    sp_try(sp_fs_copy_file_at(sp_path_at_cwd(entry->path), to, SP_FS_ATOMIC_REPLACE));
    copied++;
  }

  sp_da(sp_str_t) generated = sp_zero;
  sp_da(sp_str_t) vendored = sp_zero;
  sp_try(read_settings(mem, sp_str_lit(TREE "/include/openssl/configuration.h"), &generated));
  sp_try(read_settings(mem, sp_str_lit("config/include/openssl/configuration.h"), &vendored));

  bool equal = sp_da_size(generated) == sp_da_size(vendored);
  if (equal) {
    sp_da_for(generated, it) {
      if (!sp_str_equal(generated[it], vendored[it])) {
        equal = false;
        break;
      }
    }
  }
  if (!equal) {
    sp_log_err("config/include/openssl/configuration.h disagrees with Configure");
    return SP_ERR;
  }

  sp_log("regenerated {} files in {}", sp_fmt_uint(copied), sp_fmt_str(gen));
  return SP_OK;
}

static s32 generate_main(s32 num_args, const c8** args) {
  return generate() ? 1 : 0;
}
SP_MAIN(generate_main)
