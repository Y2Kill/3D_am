#pragma once
// Exact embedded analysis.v1 schema; equality is checked by the tests.
inline constexpr char analysis_schema[] = R"AMANALYSIS({
  "type": "object",
  "properties": {
    "format": {
      "const": "am-analysis"
    },
    "version": {
      "const": 1
    },
    "level": {
      "enum": [
        "inventory",
        "structure",
        "deep"
      ]
    },
    "profile": {
      "type": "object",
      "properties": {
        "id": {
          "type": "string"
        },
        "version": {
          "type": "integer",
          "minimum": 0
        },
        "sha256": {
          "type": "string",
          "pattern": "^[0-9a-f]{64}$"
        }
      },
      "required": [
        "id",
        "version",
        "sha256"
      ],
      "additionalProperties": false
    },
    "app_version": {
      "type": "string"
    },
    "handlers": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "version": {
            "type": "string"
          },
          "protocol": {
            "type": "integer",
            "minimum": 0
          },
          "engine_version": {
            "type": "string"
          },
          "engine_sha256": {
            "type": "string",
            "pattern": "^[0-9a-f]{64}$"
          }
        },
        "required": [
          "id",
          "version"
        ],
        "additionalProperties": false
      }
    },
    "started_at": {
      "type": "string"
    },
    "finished_at": {
      "type": "string"
    },
    "redacted": {
      "type": "boolean"
    },
    "roots": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "path": {
            "type": "string"
          }
        },
        "required": [
          "id"
        ],
        "additionalProperties": false
      }
    },
    "completeness": {
      "enum": [
        "complete",
        "incomplete"
      ]
    },
    "limits_hit": {
      "type": "array",
      "items": {
        "type": "string"
      }
    },
    "summary": {
      "type": "object",
      "properties": {
        "objects": {
          "type": "integer",
          "minimum": 0
        },
        "by_kind": {
          "type": "object",
          "additionalProperties": {
            "type": "integer",
            "minimum": 0
          }
        },
        "by_status": {
          "type": "object",
          "additionalProperties": {
            "type": "integer",
            "minimum": 0
          }
        },
        "by_type": {
          "type": "object",
          "additionalProperties": {
            "type": "integer",
            "minimum": 0
          }
        },
        "by_container": {
          "type": "object",
          "additionalProperties": {
            "type": "integer",
            "minimum": 0
          }
        },
        "by_basis": {
          "type": "object",
          "additionalProperties": {
            "type": "integer",
            "minimum": 0
          }
        },
        "filesystem_bytes": {
          "type": "string",
          "pattern": "^(0|[1-9][0-9]*)$"
        },
        "archive_bytes": {
          "type": "string",
          "pattern": "^(0|[1-9][0-9]*)$"
        }
      },
      "required": [
        "objects",
        "by_kind",
        "by_status",
        "by_type",
        "by_container",
        "by_basis",
        "filesystem_bytes",
        "archive_bytes"
      ],
      "additionalProperties": false
    },
    "objects": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "parent": {
            "type": "string"
          },
          "root": {
            "type": "string"
          },
          "path": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "source_key": {
            "type": "string"
          },
          "source": {
            "enum": [
              "filesystem",
              "archive"
            ]
          },
          "kind": {
            "enum": [
              "file",
              "directory",
              "symlink",
              "other"
            ]
          },
          "container": {
            "enum": [
              "zip",
              "rar4",
              "rar5",
              "7z"
            ]
          },
          "depth": {
            "type": "integer",
            "minimum": 0
          },
          "size": {
            "type": "string",
            "pattern": "^(0|[1-9][0-9]*)$"
          },
          "mtime_ns": {
            "type": "string",
            "pattern": "^-?(0|[1-9][0-9]*)$"
          },
          "sha256": {
            "type": "string",
            "pattern": "^[0-9a-f]{64}$"
          },
          "sha256_source": {
            "enum": [
              "computed",
              "reused_stat"
            ]
          },
          "crc32": {
            "type": "string",
            "pattern": "^[0-9a-f]{8}$"
          },
          "detected": {
            "type": "string"
          },
          "basis": {
            "enum": [
              "signature",
              "manifest",
              "extension",
              "name"
            ]
          },
          "handler": {
            "type": "string"
          },
          "handler_version": {
            "type": "string"
          },
          "dependencies": {
            "type": "array",
            "items": {
              "type": "string"
            }
          },
          "status": {
            "enum": [
              "analyzed",
              "partial",
              "unsupported",
              "unavailable",
              "skipped",
              "incomplete"
            ]
          },
          "level": {
            "enum": [
              "inventory",
              "structure",
              "deep"
            ]
          },
          "reason": {
            "type": "string"
          },
          "limit": {
            "type": "string"
          },
          "exclusion": {
            "type": "object",
            "properties": {
              "rule": {
                "type": "string"
              },
              "confidence": {
                "enum": [
                  "certain",
                  "probable"
                ]
              },
              "basis": {
                "enum": [
                  "name",
                  "signature"
                ]
              },
              "confirmed": {
                "type": "boolean"
              }
            },
            "required": [
              "rule",
              "confidence",
              "basis",
              "confirmed"
            ],
            "additionalProperties": false
          },
          "volume_set": {
            "type": "string"
          },
          "problems": {
            "type": "array",
            "items": {
              "type": "string"
            }
          },
          "reused": {
            "type": "boolean"
          },
          "name_raw_b64": {
            "type": "string",
            "pattern": "^(?:[A-Za-z0-9+/]{4})*(?:[A-Za-z0-9+/]{2}==|[A-Za-z0-9+/]{3}=)?$"
          },
          "name_encoding": {
            "type": "string"
          },
          "encoding_exact": {
            "type": "boolean"
          },
          "entry_index": {
            "type": "integer",
            "minimum": 0
          },
          "entry_path": {
            "type": "string"
          },
          "asset": {
            "type": "object",
            "properties": {
              "valid": {
                "type": "boolean"
              }
            },
            "required": [
              "valid"
            ],
            "additionalProperties": false
          }
        },
        "required": [
          "id",
          "root",
          "path",
          "source_key",
          "source",
          "kind",
          "depth",
          "handler",
          "handler_version",
          "dependencies",
          "status",
          "problems",
          "reused"
        ],
        "additionalProperties": false,
        "allOf": [
          {
            "if": {
              "properties": {
                "status": {
                  "const": "analyzed"
                }
              }
            },
            "then": {
              "required": [
                "level"
              ]
            }
          },
          {
            "if": {
              "properties": {
                "status": {
                  "enum": [
                    "partial",
                    "unsupported",
                    "unavailable",
                    "skipped"
                  ]
                }
              }
            },
            "then": {
              "required": [
                "reason"
              ]
            }
          },
          {
            "if": {
              "properties": {
                "status": {
                  "const": "incomplete"
                }
              }
            },
            "then": {
              "required": [
                "limit"
              ]
            }
          },
          {
            "if": {
              "required": [
                "sha256"
              ]
            },
            "then": {
              "required": [
                "sha256_source"
              ]
            }
          },
          {
            "if": {
              "properties": {
                "sha256_source": {
                  "const": "reused_stat"
                }
              },
              "required": [
                "sha256_source"
              ]
            },
            "then": {
              "properties": {
                "reused": {
                  "const": true
                }
              }
            }
          },
          {
            "if": {
              "properties": {
                "source": {
                  "const": "archive"
                }
              }
            },
            "then": {
              "required": [
                "parent",
                "entry_index",
                "entry_path"
              ]
            }
          }
        ]
      }
    },
    "volume_sets": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "scheme": {
            "type": "string"
          },
          "base": {
            "type": "string"
          },
          "members": {
            "type": "array",
            "items": {
              "type": "string"
            }
          },
          "confirmed": {
            "type": "boolean"
          },
          "missing_indices": {
            "type": "array",
            "items": {
              "type": "integer",
              "minimum": 0
            }
          }
        },
        "required": [
          "id",
          "scheme",
          "base",
          "members",
          "confirmed",
          "missing_indices"
        ],
        "additionalProperties": false
      }
    },
    "volume_hypotheses": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "scheme": {
            "type": "string"
          },
          "members": {
            "type": "array",
            "items": {
              "type": "string"
            }
          },
          "parts": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "members": {
                  "type": "array",
                  "items": {
                    "type": "string"
                  }
                },
                "confirmed": {
                  "type": "boolean"
                },
                "volume_set": {
                  "type": "string"
                }
              },
              "required": [
                "members",
                "confirmed"
              ],
              "additionalProperties": false
            }
          }
        },
        "required": [
          "scheme",
          "members",
          "parts"
        ],
        "additionalProperties": false
      }
    },
    "candidates": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "root": {
            "type": "string"
          },
          "base_path": {
            "type": "string"
          },
          "objects": {
            "type": "integer",
            "minimum": 0
          },
          "bytes": {
            "type": "string",
            "pattern": "^(0|[1-9][0-9]*)$"
          },
          "reasons": {
            "type": "array",
            "items": {
              "type": "string"
            }
          },
          "proposal": {
            "const": true
          }
        },
        "required": [
          "id",
          "root",
          "base_path",
          "objects",
          "bytes",
          "reasons",
          "proposal"
        ],
        "additionalProperties": false
      }
    },
    "problems": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "category": {
            "type": "string"
          },
          "objects": {
            "type": "array",
            "items": {
              "type": "string"
            }
          },
          "needs_decision": {
            "type": "boolean"
          }
        },
        "required": [
          "category",
          "objects",
          "needs_decision"
        ],
        "additionalProperties": false
      }
    },
    "measurements": {
      "type": "object",
      "properties": {
        "elapsed_ms": {
          "type": "integer",
          "minimum": 0
        },
        "peak_memory_bytes": {
          "type": "integer",
          "minimum": 0
        },
        "peak_temp_bytes": {
          "type": "integer",
          "minimum": 0
        }
      },
      "required": [
        "elapsed_ms",
        "peak_memory_bytes",
        "peak_temp_bytes"
      ],
      "additionalProperties": false
    },
    "reuse": {
      "type": "object",
      "properties": {
        "source_sha256": {
          "type": "string",
          "pattern": "^[0-9a-f]{64}$"
        },
        "reused": {
          "type": "integer",
          "minimum": 0
        },
        "reanalyzed": {
          "type": "integer",
          "minimum": 0
        }
      },
      "required": [
        "source_sha256",
        "reused",
        "reanalyzed"
      ],
      "additionalProperties": false
    }
  },
  "required": [
    "format",
    "version",
    "level",
    "profile",
    "app_version",
    "handlers",
    "started_at",
    "finished_at",
    "redacted",
    "roots",
    "completeness",
    "limits_hit",
    "summary",
    "objects",
    "volume_sets",
    "volume_hypotheses",
    "candidates",
    "problems",
    "measurements"
  ],
  "additionalProperties": false,
  "$schema": "https://json-schema.org/draft/2020-12/schema",
  "$id": "urn:am:analysis:v1",
  "title": "Resource analysis report v1",
  "allOf": [
    {
      "if": {
        "properties": {
          "redacted": {
            "const": true
          }
        }
      },
      "then": {
        "properties": {
          "roots": {
            "items": {
              "not": {
                "required": [
                  "path"
                ]
              }
            }
          }
        }
      }
    },
    {
      "if": {
        "properties": {
          "level": {
            "const": "inventory"
          }
        }
      },
      "then": {
        "properties": {
          "candidates": {
            "maxItems": 0
          },
          "objects": {
            "items": {
              "not": {
                "anyOf": [
                  {
                    "required": [
                      "detected"
                    ]
                  },
                  {
                    "required": [
                      "sha256"
                    ]
                  }
                ]
              }
            }
          }
        }
      }
    }
  ]
}
)AMANALYSIS";
