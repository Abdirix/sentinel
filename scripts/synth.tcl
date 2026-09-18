# Sentinel FPGA synthesis — Vivado non-project batch flow.
#
#   vivado -mode batch -source scripts/synth.tcl
#   vivado -mode batch -source scripts/synth.tcl -tclargs \
#       -part xc7a100tcsg324-1 -top sentinel_top -out build/fpga
#
# All -tclargs values are optional; the defaults below are used when omitted.

set script_dir   [file dirname [file normalize [info script]]]
set project_root [file dirname $script_dir]

set FPGA_PART    "xc7a100tcsg324-1"
set FPGA_TOP     "sentinel_top"
set FPGA_OUT_DIR "${project_root}/build/fpga"

# Small -tclargs parser so the same script works from build_fpga.sh.
set idx 0
while {$idx < [llength $argv]} {
    set key [lindex $argv $idx]
    if {$key eq "-part"} {
        incr idx
        set FPGA_PART [lindex $argv $idx]
    } elseif {$key eq "-top"} {
        incr idx
        set FPGA_TOP [lindex $argv $idx]
    } elseif {$key eq "-out"} {
        incr idx
        set FPGA_OUT_DIR [lindex $argv $idx]
    } else {
        puts "WARNING: synth.tcl ignoring unknown argument '$key'"
    }
    incr idx
}

if {$FPGA_PART eq "" || $FPGA_TOP eq "" || $FPGA_OUT_DIR eq ""} {
    error "synth.tcl: -part, -top and -out must be non-empty"
}

set fpga_sources [list \
    "${project_root}/hardware/ethernet_echo.sv" \
    "${project_root}/hardware/fpga/sentinel_top.sv" \
    "${project_root}/hardware/fpga/constraints.xdc"]
foreach src $fpga_sources {
    if {![file exists $src]} {
        error "synth.tcl: missing input file: $src"
    }
}

file mkdir $FPGA_OUT_DIR
puts "Sentinel synthesis: top=$FPGA_TOP part=$FPGA_PART out=$FPGA_OUT_DIR"

read_verilog -sv \
    "${project_root}/hardware/ethernet_echo.sv" \
    "${project_root}/hardware/fpga/sentinel_top.sv"
read_xdc "${project_root}/hardware/fpga/constraints.xdc"

synth_design -top $FPGA_TOP -part $FPGA_PART

write_checkpoint -force "${FPGA_OUT_DIR}/${FPGA_TOP}.dcp"
report_timing_summary -file "${FPGA_OUT_DIR}/timing_summary.rpt"
report_utilization   -file "${FPGA_OUT_DIR}/utilization.rpt"

close_project
puts "Sentinel synthesis complete: ${FPGA_OUT_DIR}/${FPGA_TOP}.dcp"
